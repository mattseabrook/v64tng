// vdx.cpp

#include <vector>
#include <fstream>
#include <filesystem>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <memory>
#include <mutex>
#include <unordered_map>
#include <stdexcept>

#include "vdx.h"
#include "vdx_stream.h"
#include "gjd.h"
#include "rl.h"
#include "bitmap.h"
#include "config.h"
#include "game.h"
#include "audio.h"
#include "music.h"
#include "window.h"
#include "assets.h"
#include "console.h"
#include "binary_file.h"

#ifdef _WIN32
#include <windows.h>
#endif

namespace
{
// RAII guard that restores the owning currentVDX after transient/non-owning playback.
struct VDXPlayOwnerGuard
{
	std::unique_ptr<VDXFile> saved;
	explicit VDXPlayOwnerGuard(std::unique_ptr<VDXFile> s) : saved(std::move(s)) {}
	~VDXPlayOwnerGuard()
	{
		(void)state.currentVDX.release(); // release the non-owning temporary
		state.currentVDX = std::move(saved);
	}
	VDXPlayOwnerGuard(const VDXPlayOwnerGuard &) = delete;
	VDXPlayOwnerGuard &operator=(const VDXPlayOwnerGuard &) = delete;
};

} // namespace


double vdxPlaybackRate(const VDXFile &vdxFile, size_t playbackFrameCount)
{
	constexpr double kHeaderFallbackFPS = 15.0;
	constexpr double kFastNavigationFPS = 26.0;
	const double headerRate =
		vdxFile.frameRate ? static_cast<double>(vdxFile.frameRate) : kHeaderFallbackFPS;
	if (vdxFile.rateOverride)
		return vdxFile.rateOverride;

	// The retail T7G player accelerates silent movement VDXes to 26 FPS.
	// Encountering an interleaved sound chunk cancels that override, and
	// SCRIPT.GRV also injects bit 15 for theater-mask/teeth actions that must
	// obey the header rate even when the stream itself is silent.
	if (!vdxFile.audioData.empty())
	{
		const double audioSeconds =
			pcmPlaybackDurationSeconds(vdxFile.audioData.size());
		const size_t frames = playbackFrameCount
			? playbackFrameCount : vdxFile.frameData.size();
		if (audioSeconds > 0.0 && frames > 1)
		{
			const double headerSeconds = static_cast<double>(frames) / headerRate;
			const double disagreement =
				std::abs(headerSeconds - audioSeconds) / audioSeconds;
			if (disagreement > 0.10)
			{
				const double synchronizedRate =
					static_cast<double>(frames) / audioSeconds;
				consoleLogf("VDX",
					"audio-clock pacing '{}' header={:.3f} FPS ({:.3f}s), "
					"PCM={:.3f}s -> {:.3f} FPS",
					vdxFile.filename, headerRate, headerSeconds,
					audioSeconds, synchronizedRate);
				return synchronizedRate;
			}
		}
		return headerRate;
	}
	if ((vdxFile.playbackFlags & (1u << 15)) != 0)
		return headerRate;
	// v32tng snapshots the active Red Book track when it configures each VDX:
	// an active track uses 100 ms steps, while a missing/ended track retains the
	// fast silent-navigation path. Installed Ogg tracks inherit that contract.
	if (redbookIsActive())
		return 10.0;
	return kFastNavigationFPS;
}

/*
===============================================================================
Function Name: vdxPlay

Description:
	- Plays a VDX animation from disk or memory.
	- Skippable with the Space key.

Parameters:
	- filename: Name of the VDX file (used for loading or identification)
	- preloadedVdx: Optional pointer to pre-loaded VDXFile object
===============================================================================
*/
static void vdxPlayInternal(
	const std::string &filename,
	VDXFile *preloadedVdx,
	bool startPreparedMusicAtFrameZero,
	bool allowSkip,
	const std::function<bool()> &complete = {})
{
	consoleLogf("VDX", "play begin '{}' source={} prepared-music={}", filename,
		preloadedVdx ? "archive" : "file", startPreparedMusicAtFrameZero);
	VDXFile vdx;
	VDXFile *vdxToUse = preloadedVdx;
	std::unique_ptr<VDXStreamDecoder> streamDecoder;

	if (!vdxToUse)
	{
		// Load from file
		if (!std::filesystem::exists(filename))
		{
#ifdef _WIN32
			MessageBoxA(nullptr, (filename + " not found!").c_str(), "Error", MB_OK | MB_ICONERROR);
#endif
			return;
		}

		std::ifstream file(filename, std::ios::binary);
		if (!file)
		{
#ifdef _WIN32
			MessageBoxA(nullptr, ("Failed to open " + filename).c_str(), "Error", MB_OK | MB_ICONERROR);
#endif
			return;
		}

		auto buffer = readBinaryFile(filename);
		vdx = parseVDXFile(filename, std::move(buffer));
		vdxToUse = &vdx;
	}

	// Standalone cutscenes are consumed sequentially.  Decode only the current
	// frame; reusable/preloaded room animations retain indexed frame storage.
	if (!preloadedVdx || vdxToUse->streamOnPlay)
	{
		vdxToUse->preferIndexed = true;
		streamDecoder = std::make_unique<VDXStreamDecoder>(*vdxToUse);
		if (streamDecoder->totalFrames == 0)
			return;
        if (!streamDecoder->decodeNextFrame([] { return processEvents(); }))
			return;
	}
	else if (!vdxToUse->parsed)
	{
		parseVDXChunks(*vdxToUse);
		vdxToUse->parsed = true;
	}
	if (vdxToUse->frameData.empty())
	{
		return;
	}

	// Save state
	double prevFPS = state.frameTiming.currentFPS;
	size_t prevFrame = state.currentFrameIndex;
	AnimationState prevAnim = state.animation;
    struct PlaybackStateGuard
    {
        double fps;
        size_t frame;
        AnimationState animation;
        bool restored = false;
        ~PlaybackStateGuard()
        {
            if (restored) return;
            try { wavStop(); } catch (...) {}
            state.frameTiming.currentFPS = fps;
            state.currentFrameIndex = frame;
            state.animation = animation;
            state.frameTiming.dirtyFrame = true;
        }
    } playbackGuard{prevFPS, prevFrame, prevAnim};
	// wavPlay() owns the dialogue music duck: any live PCM stream pulls the
	// music mix down to the dialogue level and releases it when playback ends.
	// PCM itself remains at its configured volume throughout.

	// Setup playback
	const size_t audioByteCount = vdxToUse->audioData.size();
	state.frameTiming.currentFPS = vdxPlaybackRate(
		*vdxToUse,
		streamDecoder ? streamDecoder->totalFrames : vdxToUse->frameData.size());
	const bool fadeFirstStill = (vdxToUse->playbackFlags & (1u << 9)) != 0 &&
		(vdxToUse->playbackFlags & ((1u << 5) | (1u << 7))) == 0;
	auto startAudio = [&]
	{
		if (!g_quitRequested && !vdxToUse->audioData.empty())
		{
			auto audioOwner = std::make_shared<std::vector<uint8_t>>(
				std::move(vdxToUse->audioData));
			wavPlay(audioOwner);
		}
	};
	if (!fadeFirstStill)
		startAudio();

	// Temporarily set currentVDX for rendering (non-owning during playback)
	auto savedVDX = std::move(state.currentVDX); // save ownership
	VDXPlayOwnerGuard ownerGuard{std::move(savedVDX)};
	state.currentVDX.reset(vdxToUse); // temporarily point to playing VDX (non-owning!)
	state.currentFrameIndex = 0;
	state.animation.isPlaying = true;
	state.animation.totalFrames = streamDecoder ? streamDecoder->totalFrames : vdxToUse->frameData.size();
	if ((vdxToUse->playbackFlags & (1u << 8)) != 0)
		state.animation.totalFrames = (std::min)(state.animation.totalFrames, size_t{1});
	state.animation.lastFrameTime = std::chrono::steady_clock::now();
	consoleLogf("VDX", "play configured '{}' frames={} fps={:.3f} audio-bytes={}",
		filename, state.animation.totalFrames, state.frameTiming.currentFPS,
		audioByteCount);
	state.frameTiming.dirtyFrame = true;
	if (startPreparedMusicAtFrameZero)
	{
		// The VDX is completely decoded/configured and frame zero is ready. Release
		// the paused MIDI backend here—not before vdxPlay setup—and wait until its
		// playback clock confirms it has started before presenting the frame.
		musicStartPrepared();
		state.animation.lastFrameTime = std::chrono::steady_clock::now();
	}
	// Opcode 03h fades the first decoded still, before subsequent frames/PCM.
	// BF5/BF7 skip that still and must not fade an inherited background.
	if (fadeFirstStill)
	{
		fadeInGrvPalette();
		startAudio();
		state.animation.lastFrameTime = std::chrono::steady_clock::now();
	}
	// Present the first frame immediately before processing queued window messages.
	if (!g_quitRequested)
		maybeRenderFrame(true);

	// Playback loop
	bool playing = !g_quitRequested;
	bool skipped = false;
	size_t displayedFrames = 1;
	while (playing)
	{
		if (!processEvents())
		{
			skipped = true;
			break;
		}
		if (complete && complete())
			break;

#ifdef _WIN32
		if (allowSkip && (GetAsyncKeyState(VK_SPACE) & 1))
		{
			skipped = true;
			break;
		}
#endif

		auto now = std::chrono::steady_clock::now();
		auto elapsed = now - state.animation.lastFrameTime;
				auto frameDuration = state.animation.getFrameDuration(state.frameTiming.currentFPS);
		if (elapsed >= frameDuration)
		{
			if (streamDecoder)
			{
				if (displayedFrames >= state.animation.totalFrames || !streamDecoder->decodeNextFrame([] { return processEvents(); }))
				{
					playing = false;
				}
				else
				{
					++displayedFrames;
					state.currentFrameIndex = 0;
				}
			}
			else
			{
				state.currentFrameIndex++;
				if (state.currentFrameIndex >= state.animation.totalFrames)
				{
					if (complete)
						state.currentFrameIndex = 0;
					else
					{
						playing = false;
						state.currentFrameIndex = state.animation.totalFrames - 1;
					}
				}
			}
			state.animation.lastFrameTime += frameDuration;
			state.frameTiming.dirtyFrame = true;
		}

		maybeRenderFrame();

	}

	// A skipped GRV movie still commits its final plate, matching eager playback.
	// Drain without presenting; FIRSTFRAME_NEXT_VIDEO deliberately commits frame 0.
	if (skipped && streamDecoder && preloadedVdx && !g_quitRequested &&
		(vdxToUse->playbackFlags & (1u << 8)) == 0)
	{
		wavStop();
		while (!g_quitRequested && processEvents() &&
			streamDecoder->decodeNextFrame([] { return processEvents(); })) {}
	}

	// The retail VDX player does not complete VIDEOREF until its queued PCM is
	// drained. This matters for GAMWAV speech and for movies whose final audio
	// buffer is slightly longer than their final duplicate frame.
	while (!skipped && state.pcm_playing && !g_quitRequested)
	{
		if (!processEvents())
			break;
		maybeRenderFrame();
	}

	// Restore
	wavStop();
	state.frameTiming.currentFPS = prevFPS;
	// currentVDX ownership is restored by VDXPlayOwnerGuard on scope exit
	state.currentFrameIndex = prevFrame;
	state.animation = prevAnim;
    playbackGuard.restored = true;
	state.frameTiming.dirtyFrame = true;
	consoleLogf("VDX", "play end '{}' skipped={} restored-frame={}",
		filename, skipped, prevFrame);

	if (streamDecoder)
	{
		// Stop/join before releasing any source bytes borrowed by the worker.
		streamDecoder.reset();
		if (!preloadedVdx) vdxToUse->frameData.clear();
		vdxToUse->streamOnPlay = false;
		vdxToUse->parsed = true;
		vdxToUse->streamContext.reset();
		vdxToUse->audioData.clear();
		vdxToUse->chunks.clear();
		vdxToUse->rawData.clear();
		vdxToUse->rawView = {};
		vdxToUse->externalDataOwner.reset();
	}
}

void vdxPlay(
	const std::string &filename,
	VDXFile *preloadedVdx,
	bool startPreparedMusicAtFrameZero)
{
	vdxPlayInternal(filename, preloadedVdx, startPreparedMusicAtFrameZero, true);
}

void vdxPlayUnskippable(const std::string &filename, VDXFile *preloadedVdx)
{
	vdxPlayInternal(filename, preloadedVdx, false, false);
}

void vdxPlayUntil(
	const std::string &filename,
	VDXFile *preloadedVdx,
	const std::function<bool()> &complete)
{
	vdxPlayInternal(filename, preloadedVdx, false, false, complete);
}

/*
===============================================================================
Function Name: loadSingleVDX

Description:
	- Loads a single VDX file from the specified room and VDX name.

Parameters:
	- room: The room name (e.g., "FH")
	- vdxName: The VDX file name (e.g., "f_1bc")

Return:
	- A VDXFile object containing the parsed VDX data.
===============================================================================
*/
std::expected<VDXFile, std::string> loadSingleVDX(const std::string &room, const std::string &vdxName)
{
	consoleLogf("RESOURCE", "load VDX request archive={} name={}", room, vdxName);
	// RL indexes and read-only GJD mappings are immutable after load. Keep strong
	// a bounded LRU of mappings so sequential intro resources do not repeatedly
	// open/map the same archive, and serialize cache insertion for async preload.
	static std::unordered_map<std::string, std::vector<RLEntry>> rlCache;
	struct CachedArchive
	{
		std::shared_ptr<const uint8_t> owner;
		size_t bytes;
		uint64_t lastUse;
	};
	static std::unordered_map<std::string, CachedArchive> gjdCache;
	static uint64_t cacheClock = 0;
	constexpr size_t archiveCacheLimit = 6;
	static std::mutex cacheMutex;
	const std::string rlKey = assetPath(room + ".RL").string();
	const std::string gjdPath = assetPath(room + ".GJD").string();
	RLEntry entry;
	std::shared_ptr<const uint8_t> owner;
	size_t fileSize = 0;
	{
		std::lock_guard<std::mutex> lock(cacheMutex);
		auto cacheIt = rlCache.find(rlKey);
		if (cacheIt == rlCache.end())
		{
			auto result = parseRLFile(rlKey);
			if (!result)
				return std::unexpected(result.error());
			cacheIt = rlCache.emplace(rlKey, std::move(*result)).first;
		}
		const auto &indices = cacheIt->second;
		const auto it = std::find_if(indices.begin(), indices.end(),
			[&](const auto &candidate)
			{
				std::string_view rlClean{candidate.filename};
				const auto dotPos = rlClean.find_first_of('.');
				if (dotPos != std::string_view::npos)
					rlClean.remove_suffix(rlClean.size() - dotPos);
				return rlClean == vdxName;
			});
		if (it == indices.end())
			return std::unexpected("VDX not found in RL: " + vdxName);
		entry = *it;

		const auto gjdCacheIt = gjdCache.find(gjdPath);
		if (gjdCacheIt != gjdCache.end())
		{
			owner = gjdCacheIt->second.owner;
			fileSize = gjdCacheIt->second.bytes;
			gjdCacheIt->second.lastUse = ++cacheClock;
		}
		else
		{
			auto mapped = mapFileReadOnly(gjdPath);
			if (!mapped)
				return std::unexpected(mapped.error());
			auto [mappedOwner, mappedSize] = std::move(*mapped);
			owner = std::move(mappedOwner);
			fileSize = mappedSize;
			gjdCache.emplace(gjdPath, CachedArchive{owner, fileSize, ++cacheClock});
			if (gjdCache.size() > archiveCacheLimit)
			{
				const auto oldest = std::min_element(gjdCache.begin(), gjdCache.end(),
					[](const auto &a, const auto &b) { return a.second.lastUse < b.second.lastUse; });
				// Borrowing VDX objects keep their own shared mapping owners.
				gjdCache.erase(oldest);
			}
		}
	}

	if (entry.offset > fileSize || entry.length > fileSize - entry.offset)
	{
		return std::unexpected("VDX entry exceeds GJD bounds: " + vdxName);
	}
	std::span<const uint8_t> vdxSpan{owner.get() + entry.offset, entry.length};
	consoleLogf("RESOURCE", "mapped {}/{} offset={} length={} GJD-bytes={}",
		room, vdxName, entry.offset, entry.length, fileSize);
	return parseVDXFileBorrowed(vdxName, vdxSpan, owner);
}

/*
===============================================================================
Function Name: getOrLoadVDX

Description:
	- Gets or loads a VDX file by name, managing the current VDX state.
	- If the VDX is already loaded, returns it directly.

Parameters:
	- name: The name of the VDX file to load or get.

Return:
	- A reference to the VDXFile object for the specified name.
===============================================================================
*/
VDXFile &getOrLoadVDX(const std::string &name)
{
	if (state.currentVDX && state.currentVDX->filename == name)
	{
		return *state.currentVDX;
	}
    auto prefetched = takePrefetchedVDX(state.current_room, name);
	if (state.currentVDX)
	{
		unloadVDX(state.currentVDX->filename);
	}
    if (prefetched)
    {
        state.currentVDX = std::move(prefetched);
        return *state.currentVDX;
    }
    auto result = loadSingleVDX(state.current_room, name);
	if (!result)
		throw std::runtime_error(result.error());
	VDXFile vdx = std::move(*result);
	vdx.preferIndexed = true;
	parseVDXChunks(vdx);
	state.currentVDX = std::make_unique<VDXFile>(std::move(vdx));
	return *state.currentVDX;
}

/*
===============================================================================
Function Name: unloadVDX

Description:
	- Unloads a VDX file by name, freeing its resources.
	- If the current VDX matches the name, it clears its data and deletes the pointer.

Parameters:
	- name: The name of the VDX file to unload.
===============================================================================
*/
void unloadVDX(const std::string &name)
{
	if (state.currentVDX && state.currentVDX->filename == name)
	{
		state.currentVDX->frameData.clear();
		state.currentVDX->audioData.clear();
		state.currentVDX->chunks.clear();
		state.currentVDX->rawData.clear();
		state.currentVDX->rawView = {};
		state.currentVDX->externalDataOwner.reset();
		state.currentVDX.reset();
	}
}
