// game.cpp

#include <print>
#include <unordered_map>
#include <string>
#include <string_view>
#include <algorithm>
#include <chrono>
#include <cctype>
#include <thread>
#include <filesystem>
#include <fstream>
#include <format>
#include <future>
#include <utility>
#include <cstring>
#include <cmath>
#include <bit>
#include <numbers>
#include <type_traits>

#include "game.h"
#include "window.h"
#include "music.h"
#include "audio.h"
#include "config.h"
#include "cursor.h"
#include "raycast.h"
#include "raycast_ghost.h"
#include "raycast_chase.h"
#include "assets.h"
#include "grv_runtime.h"
#include "grv_palette_fade.h"
#include "console.h"
#include "binary_file.h"

#ifdef _WIN32
#include "update.h"
#endif

// Global game state
GameState state;

//=====================================================

static std::optional<GrvRuntime> grvRuntime;
static std::string pendingGrvBackgroundSong;
static std::string activeGrvBackgroundSong;
static bool pendingGrvPaletteMerge = false;
static bool grvVideoPlayback = false;
static bool grvHoldBlackFrame = false;
static uint8_t grvPresentationLevel = 0xff;
static std::vector<uint8_t> grvFadedPresentationFrame;
static std::vector<uint8_t> grvPaletteFadeFrame;
static std::vector<uint8_t> grvPaletteFadeIndices;
static std::array<RGBColor, 256> grvPaletteFadePalette{};
static const VDXFile *grvFadeSource = nullptr;
static size_t grvFadeFrame = 0, grvFadeFirstRow = 0;
static bool grvPaletteFadeActive = false;
static bool previousGrvVideoWasForegroundStill = false;
static bool optionalVielogoPlayed = false;
static uint8_t activeRedbookSelection = 0;
static bool raycasterMenuOpen = false;
static bool grvGameMenuOpen = false;
static unsigned grvTransitionDepth = 0;
static bool basementCapturePlaying = false;
struct GhostAsset
{
    std::vector<GhostTexture> frames;
    std::shared_ptr<std::vector<uint8_t>> pcm;
    double fps = 15.0;
    double firstVisible = 0;
    size_t firstActorFrame = 0, lastActorFrame = 0;
};
struct GhostEntity
{
    std::optional<GhostAsset> asset;
    std::future<GhostAsset> preparation;
    bool queued = false, active = false;
    float x = 0, y = 0;
    double elapsed = 0;
    GhostNavigation navigation;
    GhostPoint previousPlayer;
    std::optional<std::chrono::steady_clock::time_point> speechEnded;
    std::chrono::steady_clock::time_point updated;
};
static GhostEntity ghostEntity;
static void ghostCaughtPlayer();
static bool exitBasementToCrypt();

struct BasementPose
{
    float x, y, angle;
};
static std::optional<BasementPose> pendingBasementPose;

static uint64_t savePayloadHash(std::span<const uint8_t> payload)
{
    uint64_t hash=14695981039346656037ull;
    for (const uint8_t byte : payload)
    {
        hash^=byte;
        hash*=1099511628211ull;
    }
    return hash;
}

static std::expected<void, std::string> observeNativeSave(
    bool loading, uint8_t, const std::filesystem::path &nativePath,
    std::span<const uint8_t> payload)
{
    // Keep the native payload byte-for-byte compatible with V and v32tng.
    // The companion is valid only for the exact native payload it accompanied.
    auto companion=nativePath;
    companion += ".v64tng";
    if (loading)
    {
        // LOADGAME replaces the parked session, even when the loaded room is
        // another basement save that will restore its pose at the handoff.
        raycasterMenuOpen=false;
        pendingBasementPose.reset();
        if (!config.value("raycastDungeon", true)) return {};
        std::ifstream file(companion);
        std::string marker;
        uint64_t hash=0;
        uint32_t x=0, y=0, angle=0;
        if (file >> marker >> std::hex >> hash >> x >> y >> angle &&
            marker=="v64tng-basement-1" && hash==savePayloadHash(payload))
        {
            const BasementPose pose{std::bit_cast<float>(x),
                                    std::bit_cast<float>(y), std::bit_cast<float>(angle)};
            if (std::isfinite(pose.x) && std::isfinite(pose.y) && std::isfinite(pose.angle))
                pendingBasementPose=pose;
        }
        return {};
    }
    if (!raycasterMenuOpen || !grvGameMenuOpen || !state.raycast.map)
    {
        std::error_code ignored;
        std::filesystem::remove(companion,ignored);
        if (ignored)
            return std::unexpected("Cannot remove basement save companion " + companion.string());
        return {};
    }
    const auto &p=state.raycast.player;
    std::ofstream file(companion,std::ios::trunc);
    if (!file || !(file << std::format("v64tng-basement-1 {:016x} {:08x} {:08x} {:08x}\n",
        savePayloadHash(payload),std::bit_cast<uint32_t>(p.x),
        std::bit_cast<uint32_t>(p.y),std::bit_cast<uint32_t>(p.angle))))
        return std::unexpected("Cannot write basement save companion " + companion.string());
    file.close();
    if (!file)
        return std::unexpected("Cannot close basement save companion " + companion.string());
    return {};
}

static GhostAsset prepareGhostAsset()
{
    auto loaded = loadSingleVDX("MC", "m_ghostb");
    if (!loaded) throw std::runtime_error(loaded.error());
    if (!loaded->parsed) parseVDXChunks(*loaded);
    GhostAsset result;
    result.fps = loaded->frameRate ? double(loaded->frameRate) : 15.0;
    result.pcm = std::make_shared<std::vector<uint8_t>>(std::move(loaded->audioData));
    result.frames=prepareGhostFrames(*loaded);
    size_t first=result.frames.size(), last=0;
    for (size_t i=0; i<result.frames.size(); ++i)
        if (result.frames[i].width)
        {
            first=(std::min)(first,i);
            last=i+1;
        }
    if (first==result.frames.size()) throw std::runtime_error("Ghost has no actor frames");
    result.firstActorFrame=first; result.lastActorFrame=last;
    result.firstVisible=first/result.fps;
    // Only prepared textures, PCM and timing survive; no VDX player state.
    return result;
}

static void updateGhostSpatialAudio()
{
    const auto &p=state.raycast.player;
    const float dx=ghostEntity.x-p.x, dy=ghostEntity.y-p.y;
    const float distance=std::hypot(dx,dy);
    const auto hit=castRay(*state.raycast.map,p.x,p.y,
        dx/(std::max)(distance,0.001f),dy/(std::max)(distance,0.001f));
    setPcmSpatialPosition(-dx*std::sin(p.angle)+dy*std::cos(p.angle),
        dx*std::cos(p.angle)+dy*std::sin(p.angle),hit.distance+0.1f<distance);
}

static void updateRaycastGhost()
{
    auto &g=ghostEntity;
    const auto now=std::chrono::steady_clock::now();
    if (gameConsoleActive())
    {
        g.updated=now;
        g.previousPlayer={state.raycast.player.x,state.raycast.player.y};
        resetRaycastInput();
        return;
    }
    if (g.queued && !state.pcm_playing && !g.speechEnded) g.speechEnded=now;
    if (g.preparation.valid() && g.preparation.wait_for(std::chrono::seconds(0))==std::future_status::ready)
    {
        try { g.asset=g.preparation.get(); }
        catch (const std::exception &error)
        {
            consoleLogf("ENGINE","Ghost preparation: {}",error.what());
            g.queued=false;
        }
    }
    if (g.queued && g.asset && g.speechEnded && now-*g.speechEnded >= std::chrono::seconds(1)
        && !state.pcm_playing && !gameConsoleActive())
    {
        const auto &p=state.raycast.player;
        const auto spawn=g.navigation.spawnBehind(*state.raycast.map,{p.x,p.y},p.angle);
        if (spawn)
        {
            g.x=spawn->x; g.y=spawn->y;
            g.previousPlayer={p.x,p.y};
            g.queued=false; g.active=true; g.elapsed=0; g.updated=now;
            updateGhostSpatialAudio();
            wavPlaySpatial(g.asset->pcm);
        }
    }
    if (!g.active || !g.asset) return;
    const double dt=std::chrono::duration<double>(now-g.updated).count();
    g.updated=now; g.elapsed+=dt;
    const auto &p=state.raycast.player;
    const float arrival=ghostArrival(g.elapsed,g.asset->firstVisible);
    const bool crossed=arrival>0 && ghostSweptContact(*state.raycast.map,
        {g.x,g.y},g.previousPlayer,{p.x,p.y});
    g.previousPlayer={p.x,p.y};
    // Default walking is 12 units/sec. Six lets the player escape on foot,
    // while giving a stationary player a short, readable reaction window.
    const float speed=std::clamp(p.walkSpeed*60.0f*0.65f,1.5f,6.0f);
    const auto position=g.navigation.advance(*state.raycast.map,{g.x,g.y},{p.x,p.y},
        float(std::clamp(dt,0.0,0.1))*speed*arrival);
    g.x=position.x; g.y=position.y;
    updateGhostSpatialAudio();
    if (crossed || (arrival>0 && ghostContact(*state.raycast.map,{g.x,g.y},{p.x,p.y})))
    {
        g.active=false;
        ghostCaughtPlayer();
        return;
    }
    // The sprite frame and world position change without any player input.
    state.frameTiming.dirtyFrame=true;
}

// Prepared world sprites never own input, currentVDX or the game animation
// clock. GPU renderers consume the packed texture; CPU uses the same asset.
bool raycastIntroActive() { return ghostEntity.active; }

// Header: active, width, height, world x/y, opacity, world height, frame blend.
// RGBA pixels follow in the now-unused edge lookup binding.
const std::vector<uint32_t> &raycastEntityPixels()
{
    constexpr size_t pixels=256*256;
    static std::vector<uint32_t> words(8+pixels*2,0);
    static const GhostTexture *previous=nullptr, *previousNext=nullptr;
    words[0]=0;
    const auto &g=ghostEntity;
    if (!g.active || !g.asset) { previous=previousNext=nullptr; return words; }
    const auto sample=ghostChaseFrame(g.elapsed,g.asset->fps,g.asset->firstActorFrame,g.asset->lastActorFrame);
    const auto &texture=g.asset->frames[sample.first];
    const auto &next=g.asset->frames[sample.second];
    if (!texture.width && !next.width) return words;
    const auto pack=[&](const GhostTexture &frame, size_t start)
    {
        for (size_t i=0; i<pixels; ++i)
        {
            if (frame.rgba.empty()) { words[start+i]=0; continue; }
            const auto *p=frame.rgba.data()+i*4;
            words[start+i]=uint32_t(p[0])|(uint32_t(p[1])<<8)|(uint32_t(p[2])<<16)|(uint32_t(p[3])<<24);
        }
    };
    if (previous!=&texture) { pack(texture,8); previous=&texture; }
    if (previousNext!=&next) { pack(next,8+pixels); previousNext=&next; }
    words[0]=1; words[1]=256; words[2]=256;
    words[3]=std::bit_cast<uint32_t>(g.x); words[4]=std::bit_cast<uint32_t>(g.y);
    words[5]=std::bit_cast<uint32_t>(ghostArrival(g.elapsed,g.asset->firstVisible));
    words[6]=std::bit_cast<uint32_t>(config.value("raycastScale",3.0f)*1.4f);
    words[7]=std::bit_cast<uint32_t>(sample.weight);
    return words;
}

void compositeRaycastIntro(uint8_t *bgra, int pitch, int width, int height)
{
    const auto &g=ghostEntity;
    if (!g.active || !g.asset || !state.raycast.map || width <= 0 || height <= 0) return;
    const auto sample=ghostChaseFrame(g.elapsed,g.asset->fps,g.asset->firstActorFrame,g.asset->lastActorFrame);
    const auto &texture=g.asset->frames[sample.first];
    const auto &next=g.asset->frames[sample.second];
    if (!texture.width && !next.width) return;
    const auto &p=state.raycast.player;
    const float angleCos=std::cos(p.angle), angleSin=std::sin(p.angle);
    const float dx=g.x-p.x, dy=g.y-p.y;
    const float depth=dx*angleCos+dy*angleSin;
    if (depth<=0.1f) return;
    const float side=-dx*angleSin+dy*angleCos;
    const float tangent=std::tan(p.fov*0.5f*config.value("raycastFovMul",1.0f));
    const float focalX=width*0.5f/tangent, focalY=height*0.5f/tangent;
    const float visualScale=config.value("raycastScale",3.0f);
    const float spriteHeight=focalY*visualScale*1.4f/depth;
    const float spriteWidth=spriteHeight;
    const float left=width*0.5f+side*focalX/depth-spriteWidth*0.5f;
    const float bottom=height*0.5f+focalY*visualScale/depth;
    const float top=bottom-spriteHeight*(248.0f/256.0f);
    const float alpha=ghostArrival(g.elapsed,g.asset->firstVisible)*ghostVisibility(std::hypot(dx,dy));
    const int x0=(std::max)(0,int(std::floor(left))), x1=(std::min)(width,int(std::ceil(left+spriteWidth)));
    const int y0=(std::max)(0,int(std::floor(top))), y1=(std::min)(height,int(std::ceil(top+spriteHeight)));
    if (x0 >= x1 || y0 >= y1 || alpha <= 0.0f) return;

    struct ColumnRay
    {
        float directionX = 0.0f, directionY = 0.0f, length = 1.0f;
        uint64_t generation = 0;
    };
    static std::vector<ColumnRay> columnRays;
    static int cachedWidth = 0;
    static float cachedTangent = 0.0f, cachedAngle = 0.0f;
    static uint64_t rayGeneration = 1;
    if (cachedWidth != width || cachedTangent != tangent || cachedAngle != p.angle)
    {
        columnRays.resize(static_cast<size_t>(width));
        cachedWidth = width;
        cachedTangent = tangent;
        cachedAngle = p.angle;
        ++rayGeneration;
    }
    struct SpriteRow { size_t source, destination; };
    static std::vector<SpriteRow> rows;
    rows.resize(static_cast<size_t>(y1 - y0));
    for (int y=y0; y<y1; ++y)
    {
        const int sy=std::clamp(int((y+0.5f-top)/spriteHeight*256),0,255);
        rows[static_cast<size_t>(y-y0)]={size_t(sy)*256*4, size_t(y)*pitch};
    }
    const float firstWeight=1.0f-sample.weight;
    for (int x=x0; x<x1; ++x)
    {
        auto &ray=columnRays[static_cast<size_t>(x)];
        if (ray.generation != rayGeneration)
        {
            const float camera=(2.0f*(x+0.5f)/width-1.0f)*tangent;
            const float angle=p.angle+std::atan(camera);
            ray.directionX=std::cos(angle);
            ray.directionY=std::sin(angle);
            ray.length=std::sqrt(1.0f+camera*camera);
            ray.generation=rayGeneration;
        }
        // Cast against the live map each frame; only projection math is cached.
        const auto wall=castRay(*state.raycast.map,p.x,p.y,ray.directionX,ray.directionY);
        if (wall.hitWall && wall.distance/ray.length<depth) continue;
        const int sx=std::clamp(int((x+0.5f-left)/spriteWidth*256),0,255);
        for (const auto &row : rows)
        {
            const size_t pixel=row.source+size_t(sx)*4;
            float coverage=0, color[3]={};
            const auto blend=[&](const GhostTexture &frame, float weight)
            {
                if (frame.rgba.empty()) return;
                const auto *src=frame.rgba.data()+pixel;
                const float a=src[3]/255.0f*weight;
                coverage+=a;
                for (int c=0; c<3; ++c) color[c]+=src[c]*a;
            };
            blend(texture,firstWeight); blend(next,sample.weight);
            auto *dst=bgra+row.destination+x*4;
            for (int c=0; c<3; ++c)
                dst[2-c]=uint8_t(std::clamp(dst[2-c]*(1.0f-alpha*coverage)+color[c]*alpha,0.0f,255.0f));
        }
    }
}

struct PreparedGrvVideo
{
	std::unique_ptr<VDXFile> file;
	std::string error;
};
using PreparedGrvVideos = std::vector<PreparedGrvVideo>;
static void syncSceneMusicMix();
static void applyGrvTransition(
	const GrvTransition &transition,
	bool synchronizeMusicWithFirstVideo = false,
	std::future<PreparedGrvVideos> *preloadFuture = nullptr);

namespace
{
constexpr size_t kCanvasWidth = 640;
constexpr size_t kCanvasHeight = 480;
constexpr size_t kVideoHeight = 320;
constexpr size_t kVideoTop = 80;
constexpr size_t kPixelBytes = 3;

constexpr uint16_t effectiveGrvVideoFlags(
	uint16_t flags, bool &previousForegroundStill)
{
	// The native VDX player implicitly enables foreground compositing when a
	// normal animation immediately follows a VIDEO_TRANSITION_REF. LI.GRV uses
	// this exact stateful rule: li_stnXX installs a protection mask, then the
	// shared li_let_i animation is clipped to the selected letter. Without the
	// inherited flag, that common animation draws every solution letter.
	uint16_t effective = flags;
	const bool foregroundStill = (flags & (1u << 1)) != 0;
	const bool firstFrameOnly = (flags & (1u << 8)) != 0;
	if (previousForegroundStill && !foregroundStill && !firstFrameOnly)
		effective |= 1u << 7;
	previousForegroundStill = foregroundStill;
	return effective;
}

static_assert([]
{
	bool previousForegroundStill = false;
	const uint16_t station = effectiveGrvVideoFlags(
		(1u << 1) | (1u << 2), previousForegroundStill);
	const uint16_t letter = effectiveGrvVideoFlags(0, previousForegroundStill);
	return (station & (1u << 7)) == 0 &&
		(letter & (1u << 7)) != 0 && !previousForegroundStill;
}(), "a foreground still must mask the immediately following animation");

void resizeAndMaterializeFrame(std::span<const uint8_t> indices,
                               std::span<const RGBColor> palette,
                               std::vector<uint8_t> &frame)
{
    frame.resize(indices.size() * kPixelBytes);
    materializeIndexedFrame(indices, palette, frame);
}

// Rebuild the indexed foreground and retain the decoded RGB video band.
void presentGrvForegroundOverBackground()
{
	resizeAndMaterializeFrame(
		state.grvForegroundIndices, state.grvPalette, state.grvForegroundFrame);
	if (state.grvBackgroundFrame.size() ==
		kCanvasWidth * kVideoHeight * kPixelBytes)
	{
		std::memcpy(
			state.grvForegroundFrame.data() +
				kVideoTop * kCanvasWidth * kPixelBytes,
			state.grvBackgroundFrame.data(), state.grvBackgroundFrame.size());
	}
	state.grvForegroundActive = true;
	state.frameTiming.dirtyFrame = true;
}

void composeGrvForegroundFromBackground()
{
	// Compose a background for text presentation, retaining both 80-row bars.
	if (state.grvForegroundIndices.size() != kCanvasWidth * kCanvasHeight)
		state.grvForegroundIndices.assign(kCanvasWidth * kCanvasHeight, 0);
	if (state.grvBackgroundIndices.size() == kCanvasWidth * kVideoHeight)
	{
		std::memcpy(
			state.grvForegroundIndices.data() + kVideoTop * kCanvasWidth,
			state.grvBackgroundIndices.data(), state.grvBackgroundIndices.size());
	}
	presentGrvForegroundOverBackground();
}

// Opcode 22h saves the visible 640x320 band; its historical name reverses
// the native copy direction. When a video is visible, background already owns
// that band. A displayed text/rectangle surface must be snapshotted explicitly.
void snapshotGrvDisplayToBackground()
{
	if (!state.grvForegroundActive) return;
	if (state.grvForegroundIndices.size() == kCanvasWidth * kCanvasHeight)
	{
		const auto first = state.grvForegroundIndices.begin() +
			static_cast<std::ptrdiff_t>(kVideoTop * kCanvasWidth);
		state.grvBackgroundIndices.assign(first,
			first + static_cast<std::ptrdiff_t>(kVideoHeight * kCanvasWidth));
	}
	if (state.grvForegroundFrame.size() == kCanvasWidth * kCanvasHeight * kPixelBytes)
	{
		const auto first = state.grvForegroundFrame.begin() +
			static_cast<std::ptrdiff_t>(kVideoTop * kCanvasWidth * kPixelBytes);
		state.grvBackgroundFrame.assign(first,
			first + static_cast<std::ptrdiff_t>(kVideoHeight * kCanvasWidth * kPixelBytes));
	}
}

void copyGrvBackgroundRectangleToForeground(const GrvCopyRectCommand &rectangle)
{
	if (state.grvForegroundIndices.size() != kCanvasWidth * kCanvasHeight ||
		state.grvBackgroundIndices.size() != kCanvasWidth * kVideoHeight)
		return;
	const size_t left = (std::min<size_t>)(rectangle.left, kCanvasWidth);
	const size_t right = (std::min<size_t>)(rectangle.right, kCanvasWidth);
	const size_t top = (std::max<size_t>)(rectangle.top, kVideoTop);
	const size_t bottom = (std::min<size_t>)(
		rectangle.bottom, kVideoTop + kVideoHeight - 1);
	if (right <= left || bottom < top)
		return;
	// Despite its historical COPY_RECT_TO_BG name, opcode 37h restores the
	// persistent VDX background into the displayed foreground in both native
	// engines. Win32 1.02b1 copies (right-left) bytes for rows top..bottom.
	// Trace 20260825-223925 confirms that LI.GRV uses this after every letter.
	const size_t rowBytes = right - left;
	for (size_t y = top; y <= bottom; ++y)
	{
		const size_t source = (y - kVideoTop) * kCanvasWidth + left;
		const size_t destination = y * kCanvasWidth + left;
		std::memcpy(state.grvForegroundIndices.data() + destination,
			state.grvBackgroundIndices.data() + source, rowBytes);
	}
	resizeAndMaterializeFrame(
		state.grvForegroundIndices, state.grvPalette, state.grvForegroundFrame);
	state.grvForegroundActive = true;
	state.frameTiming.dirtyFrame = true;
}

std::vector<uint8_t> loadSphinxFont()
{
	try { return readBinaryFile(assetPath("SPHINX.FNT")); }
	catch (const std::exception &) { return {}; }
}

void printGrvString(const GrvPrintCommand &command)
{
	if (state.grvForegroundIndices.size() != kCanvasWidth * kCanvasHeight)
		composeGrvForegroundFromBackground();
	static const std::vector<uint8_t> font = loadSphinxFont();
	if (font.size() < 0xca)
		return;

	// Both native players clear the entire foreground band before drawing.
	std::fill_n(state.grvForegroundIndices.begin(),
		kCanvasWidth * kVideoTop, 0);
	auto glyphOffset = [&](unsigned char ch) -> std::optional<size_t>
	{
		const size_t table = 0x80 + static_cast<size_t>(font[ch]) * 2;
		if (table + 1 >= font.size())
			return std::nullopt;
		return static_cast<size_t>(font[table] | font[table + 1] << 8);
	};
	size_t textWidth = 0;
	for (const unsigned char ch : command.text)
		if (const auto offset = glyphOffset(ch); offset && *offset < font.size())
			textWidth += static_cast<size_t>(font[*offset]) + 1;
	size_t x = textWidth < kCanvasWidth ? (kCanvasWidth - textWidth) / 2 : 0;

	for (const unsigned char ch : command.text)
	{
		const auto start = glyphOffset(ch);
		if (!start || *start + 2 > font.size())
			continue;
		const size_t width = font[*start];
		const size_t leadingBlankRows = font[*start + 1];
		size_t source = *start + 2;
		size_t row = leadingBlankRows;
		// Native glyphs are width, leading-blank-row count, then packed indexed
		// rows terminated by FFh. Retail V advances one extra blank column after
		// every character; that column is included in its centering measurement.
		while (source < font.size() && font[source] != 0xff)
		{
			if (source + width > font.size() || 16 + row >= kVideoTop)
				break;
			for (size_t column = 0; column < width && x + column < kCanvasWidth; ++column)
			{
				const size_t pixel = (16 + row) * kCanvasWidth + x + column;
				state.grvForegroundIndices[pixel] = font[source + column];
			}
			source += width;
			++row;
		}
		x += width + 1;
	}
	// PRINTSTRING draws in the top bar. Preserve the visible RGB video underneath.
	presentGrvForegroundOverBackground();
}

std::span<const uint8_t> applyGrvPresentationLevel(
	std::span<const uint8_t> pixels)
{
	if (grvPresentationLevel == 0xff || pixels.empty())
		return pixels;
	grvFadedPresentationFrame.resize(pixels.size());
	static std::array<uint8_t, 256> gain{};
	static unsigned cachedLevel = 256;
	if (cachedLevel != grvPresentationLevel)
	{
		for (unsigned value = 0; value < gain.size(); ++value)
			gain[value] = static_cast<uint8_t>((value * grvPresentationLevel + 127u) / 255u);
		cachedLevel = grvPresentationLevel;
	}
	for (size_t index = 0; index < pixels.size(); ++index)
		grvFadedPresentationFrame[index] = gain[pixels[index]];
	return grvFadedPresentationFrame;
}
} // namespace

IndexedPresentation indexedPresentationPixels(const VDXFile *vdx, size_t frameIndex)
{
    if (!grvPaletteFadeIndices.empty())
        return {grvPaletteFadeIndices, grvPaletteFadePalette, grvFadeSource, grvFadeFrame, grvFadeFirstRow};
    if (!grvPaletteFadeFrame.empty()) return {};
    IndexedPresentation result;
    if (grvHoldBlackFrame && !grvVideoPlayback)
    {
        static const std::vector<uint8_t> black(kCanvasWidth * kVideoHeight, 0);
        result.indices = black;
        return result;
    }
    if (!vdx || vdx->frameData.empty()) return {};
    frameIndex = (std::min)(frameIndex, vdx->frameData.size() - 1);
    if (state.grvForegroundActive && !grvVideoPlayback && vdx == state.currentVDX.get() &&
        state.grvForegroundIndices.size() == kCanvasWidth * kCanvasHeight)
    {
        result.indices = std::span<const uint8_t>{state.grvForegroundIndices}.subspan(
            kVideoTop * kCanvasWidth, kCanvasWidth * kVideoHeight);
        result.palette = state.grvPalette;
    }
    else
    {
        if (frameIndex >= vdx->frameIndices.size() || !vdx->frameIndices[frameIndex]) return {};
        result.indices = *vdx->frameIndices[frameIndex];
        result.source = vdx->width == static_cast<int>(kCanvasWidth) &&
            (vdx->height == static_cast<int>(kVideoHeight) || vdx->height == static_cast<int>(kCanvasHeight))
            ? vdx : nullptr;
        result.frame = frameIndex;
        if (result.indices.size() == kCanvasWidth * kCanvasHeight)
        {
            result.firstRow = kVideoTop;
            result.indices = result.indices.subspan(kVideoTop * kCanvasWidth, kCanvasWidth * kVideoHeight);
        }
        else if (result.indices.size() != kCanvasWidth * kVideoHeight) return {};
        result.palette = vdxFramePalette(*vdx, frameIndex);
    }
    if (grvPresentationLevel != 0xff)
        for (auto &color : result.palette)
        {
            color.r = static_cast<uint8_t>((unsigned(color.r) * grvPresentationLevel + 127u) / 255u);
            color.g = static_cast<uint8_t>((unsigned(color.g) * grvPresentationLevel + 127u) / 255u);
            color.b = static_cast<uint8_t>((unsigned(color.b) * grvPresentationLevel + 127u) / 255u);
        }
    return result;
}

std::span<const uint8_t> presentationPixels(const VDXFile *vdx, size_t frameIndex)
{
    if (!grvPaletteFadeIndices.empty())
    {
        grvFadedPresentationFrame.resize(grvPaletteFadeIndices.size() * 3);
        materializeIndexedFrame(grvPaletteFadeIndices, grvPaletteFadePalette, grvFadedPresentationFrame);
        return grvFadedPresentationFrame;
    }
	if (!grvPaletteFadeFrame.empty())
		return grvPaletteFadeFrame;
	if (grvHoldBlackFrame && !grvVideoPlayback)
	{
		static const std::vector<uint8_t> blackFrame(
			kCanvasWidth * kVideoHeight * kPixelBytes, 0);
		return blackFrame;
	}
	if (!vdx || vdx->frameData.empty())
		return {};
	frameIndex = (std::min)(frameIndex, vdx->frameData.size() - 1);
	const auto source = vdxFramePixels(*vdx, frameIndex);
	if (state.grvForegroundActive && vdx == state.currentVDX.get() &&
		state.grvForegroundIndices.size() == kCanvasWidth * kCanvasHeight)
	{
		if (!grvVideoPlayback && state.grvForegroundFrame.size() ==
			kCanvasWidth * kCanvasHeight * kPixelBytes)
		{
			return applyGrvPresentationLevel(
				std::span<const uint8_t>{state.grvForegroundFrame}.subspan(
					kVideoTop * kCanvasWidth * kPixelBytes,
					kCanvasWidth * kVideoHeight * kPixelBytes));
		}
	}
	if (source.size() == kCanvasWidth * kVideoHeight * kPixelBytes)
		return applyGrvPresentationLevel(source);
	if (source.size() == kCanvasWidth * kCanvasHeight * kPixelBytes)
	{
		return applyGrvPresentationLevel(
			std::span<const uint8_t>{source}.subspan(
				kVideoTop * kCanvasWidth * kPixelBytes,
				kCanvasWidth * kVideoHeight * kPixelBytes));
	}
	state.composedPresentationFrame.assign(
		kCanvasWidth * kVideoHeight * kPixelBytes, 0);
	const size_t rowBytes = kCanvasWidth * kPixelBytes;
	if (source.size() % rowBytes == 0)
	{
		const size_t sourceRows = source.size() / rowBytes;
		const size_t copyRows = (std::min)(sourceRows, kVideoHeight);
		const size_t sourceTop = (sourceRows - copyRows) / 2;
		const size_t destinationTop = (kVideoHeight - copyRows) / 2;
		std::memcpy(state.composedPresentationFrame.data() + destinationTop * rowBytes,
			source.data() + sourceTop * rowBytes, copyRows * rowBytes);
	}
	return applyGrvPresentationLevel(state.composedPresentationFrame);
}

// Both renderers obtain the same immutable-source fade through presentationPixels.
// Pump messages in short slices while holding the VDX frame and command order.
static void runGrvPaletteFade(bool fadeIn)
{
    const auto indexed = indexedPresentationPixels(state.currentVDX.get(), state.currentFrameIndex);
    const auto pixels = indexed.indices.empty()
        ? presentationPixels(state.currentVDX.get(), state.currentFrameIndex) : std::span<const uint8_t>{};
	const std::vector<uint8_t> source(pixels.begin(), pixels.end());
	struct FadeScope
	{
		FadeScope() { grvPaletteFadeActive = true; }
		~FadeScope()
		{
			grvPaletteFadeFrame.clear();
            grvPaletteFadeIndices.clear();
            grvFadeSource = nullptr;
			grvPaletteFadeActive = false;
		}
	} fadeScope;
	grvPaletteFadeFrame.resize(source.size());
    grvPaletteFadeIndices.assign(indexed.indices.begin(), indexed.indices.end());
    grvFadeSource = indexed.source;
    grvFadeFrame = indexed.frame;
    grvFadeFirstRow = indexed.firstRow;
	const auto started = std::chrono::steady_clock::now();
	unsigned previousTick = grvPaletteFadeTicks + 1;
	while (!g_quitRequested)
	{
		const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
			std::chrono::steady_clock::now() - started).count();
		const unsigned tick = static_cast<unsigned>((std::min)(
			elapsed / grvPaletteFadeTickMs, static_cast<decltype(elapsed)>(grvPaletteFadeTicks)));
		if (tick != previousTick)
		{
            if (!grvPaletteFadeIndices.empty())
            {
                const auto gains = grvPaletteFadeGains(fadeIn, tick);
                for (size_t i = 0; i < grvPaletteFadePalette.size(); ++i)
                {
                    const auto color = indexed.palette[i];
                    grvPaletteFadePalette[i] = {
                        static_cast<uint8_t>(color.r * gains[0] / 256u),
                        static_cast<uint8_t>(color.g * gains[1] / 256u),
                        static_cast<uint8_t>(color.b * gains[2] / 256u)};
                }
            }
            else scaleGrvPaletteFade(source, grvPaletteFadeFrame, fadeIn, tick);
			state.frameTiming.dirtyFrame = true;
			maybeRenderFrame(true);
			previousTick = tick;
		}
		if (tick == grvPaletteFadeTicks || !processEvents())
			break;
		std::this_thread::sleep_for(std::chrono::milliseconds(2));
	}
}

void fadeInGrvPalette()
{
	runGrvPaletteFade(true);
}

static void fadeOutGrvPaletteAndClear()
{
	runGrvPaletteFade(false);
	// Retail [0042133C] is the 640x480 foreground, not saved background
	// [004212D0]. Keep the background and source palette for later copies.
	state.grvForegroundIndices.assign(kCanvasWidth * kCanvasHeight, 0);
	state.grvForegroundFrame.assign(kCanvasWidth * kCanvasHeight * kPixelBytes, 0);
	state.grvForegroundActive = true;
	grvHoldBlackFrame = true;
	state.frameTiming.dirtyFrame = true;
	if (!g_quitRequested)
		maybeRenderFrame(true);
}

struct GrvPreloadState
{
	bool streamVideos = true;
	std::vector<uint8_t> backgroundFrame;
	std::vector<uint8_t> backgroundIndices;
	std::vector<uint8_t> foregroundBandIndices;
	std::array<RGBColor, 256> palette{};
	bool paletteMergeOnce = false;
	bool previousForegroundStill = false;
	bool foregroundActive = false;
};

static GrvPreloadState captureGrvPreloadState()
{
	GrvPreloadState result{
		.backgroundFrame = state.grvBackgroundFrame,
		.backgroundIndices = state.grvBackgroundIndices,
		.foregroundBandIndices = {},
		.palette = state.grvPalette,
		.paletteMergeOnce = pendingGrvPaletteMerge,
		.previousForegroundStill = previousGrvVideoWasForegroundStill,
		.foregroundActive = state.grvForegroundActive};
	result.streamVideos = config.value("streamingVideo", true);
	if (state.grvForegroundIndices.size() == kCanvasWidth * kCanvasHeight)
	{
		const auto first = state.grvForegroundIndices.begin() +
			static_cast<std::ptrdiff_t>(kVideoTop * kCanvasWidth);
		result.foregroundBandIndices.assign(
			first, first + static_cast<std::ptrdiff_t>(kVideoHeight * kCanvasWidth));
	}
	else
		result.foregroundBandIndices.assign(kVideoHeight * kCanvasWidth, 0);
	return result;
}

static size_t decodedVideoBytes(const VDXFile &video)
{
	size_t bytes = video.audioData.size();
	auto countBuffers = [&](const auto &frames) {
		const std::vector<uint8_t> *previous = nullptr;
		for (const auto &frame : frames)
		{
			if (frame && frame.get() != previous)
				bytes += frame->size();
			previous = frame.get();
		}
	};
	countBuffers(video.frameData);
	countBuffers(video.frameIndices);
	bytes += (video.framePalettes.size() + video.paletteTable.size()) * sizeof(std::array<RGBColor, 256>);
	bytes += video.framePaletteIds.size() * sizeof(uint32_t);
	return bytes;
}

static PreparedGrvVideos preloadGrvTransition(
	GrvTransition transition,
	GrvPreloadState decodeState)
{
	const auto started = std::chrono::steady_clock::now();
	PreparedGrvVideos prepared;
	prepared.reserve(transition.videos.size());
	if (decodeState.streamVideos)
	{
		// Prefetch mapped compressed sources only. Each movie captures the actual
		// ordered VM presentation state immediately before its worker starts.
		for (const auto &video : transition.videos)
		{
			PreparedGrvVideo item;
			if (grvRuntime)
			{
				if (const auto resource = grvRuntime->resolve(video.ref))
				{
					auto file = loadSingleVDX(std::string(resource->archive), resource->stem());
					if (file) item.file = std::make_unique<VDXFile>(std::move(*file));
					else item.error = file.error();
				}
				else item.error = "Unresolved GRV resource";
			}
			prepared.push_back(std::move(item));
		}
		return prepared;
	}
	bool contextReliable = true;
	size_t decodedBytes = 0;

	auto process = [&](const GrvPresentationCommand &command)
	{
		std::visit([&](const auto &value)
		{
			using T = std::decay_t<decltype(value)>;
			if constexpr (std::is_same_v<T, GrvVideoCommand>)
			{
				const uint16_t effectiveFlags = effectiveGrvVideoFlags(
					value.flags, decodeState.previousForegroundStill);
				PreparedGrvVideo item;
				if (!contextReliable)
				item.error = "preload context unavailable after an earlier decode failure";
				else if (!grvRuntime)
				item.error = "GRV runtime unavailable";
				else if (const auto resource = grvRuntime->resolve(value.ref))
				{
					auto loaded = loadSingleVDX(
						std::string(resource->archive), resource->stem());
					if (!loaded)
						item.error = loaded.error();
					else
					{
						try
						{
							VDXDecodeContext context{
								.background = decodeState.backgroundFrame,
								.backgroundIndices = decodeState.backgroundIndices,
								.foregroundIndices = decodeState.foregroundBandIndices,
								.palette = decodeState.palette,
								.mergePaletteOnce = decodeState.paletteMergeOnce};
							loaded->preferIndexed = true;
							loaded->preferIndexed = true;
			parseVDXChunks(*loaded, context, effectiveFlags);
							loaded->parsed = true;
							loaded->rateOverride = value.rateOverride;
							if (loaded->paletteMergeConsumed)
								decodeState.paletteMergeOnce = false;

							if ((effectiveFlags & (1u << 1)) != 0)
							{
								if (!loaded->frameIndices.empty() &&
									loaded->frameIndices.front()->size() ==
										kVideoHeight * kCanvasWidth)
									decodeState.foregroundBandIndices =
										*loaded->frameIndices.front();
							}
							else if (!loaded->frameData.empty())
							{
								const size_t persistentFrame =
									(effectiveFlags & (1u << 8)) != 0
										? 0 : loaded->frameData.size() - 1;
								const auto persistentPixels = vdxFramePixels(*loaded, persistentFrame);
								decodeState.backgroundFrame.assign(persistentPixels.begin(), persistentPixels.end());
								loaded->materializedFrame = {};
								if (persistentFrame < loaded->frameIndices.size())
									decodeState.backgroundIndices =
										*loaded->frameIndices[persistentFrame];
								else
									decodeState.backgroundIndices.clear();
								decodeState.palette = vdxFramePalette(*loaded, persistentFrame);
								// VIDEOREF updates the native background/display surface,
								// but it does not replace the persistent foreground matte.
								// GRATE.GRV installs mgpuzbkd there once, then every
								// flag-7 movement uses it to erase the old grate position.
								// Opcode 37h restores the saved background into the matte.
								decodeState.foregroundActive = false;
							}
							decodedBytes += decodedVideoBytes(*loaded);
							item.file =
								std::make_unique<VDXFile>(std::move(*loaded));
						}
						catch (const std::exception &error)
						{
							item.error = error.what();
						}
					}
				}
				else
					item.error = std::format(
						"unresolved GRV video ref 0x{:04X}", value.ref);
				if (!item.file)
					contextReliable = false;
				prepared.push_back(std::move(item));
			}
			else if constexpr (std::is_same_v<T, GrvCopyBackgroundCommand>)
			{
				if (decodeState.foregroundActive &&
					decodeState.foregroundBandIndices.size() == kVideoHeight * kCanvasWidth)
				{
					decodeState.backgroundIndices = decodeState.foregroundBandIndices;
					resizeAndMaterializeFrame(decodeState.backgroundIndices,
						decodeState.palette, decodeState.backgroundFrame);
				}
			}
			else if constexpr (std::is_same_v<T, GrvCopyRectCommand>)
			{
				if (decodeState.backgroundIndices.size() !=
						kVideoHeight * kCanvasWidth ||
					decodeState.foregroundBandIndices.size() !=
						kVideoHeight * kCanvasWidth)
					return;
				decodeState.foregroundActive = true;
				const size_t left =
					(std::min<size_t>)(value.left, kCanvasWidth);
				const size_t right =
					(std::min<size_t>)(value.right, kCanvasWidth);
				const size_t top =
					(std::max<size_t>)(value.top, kVideoTop);
				const size_t bottom = (std::min<size_t>)(
					value.bottom, kVideoTop + kVideoHeight - 1);
				if (right <= left || bottom < top)
					return;
				for (size_t y = top; y <= bottom; ++y)
				{
					const size_t offset =
						(y - kVideoTop) * kCanvasWidth + left;
					std::memcpy(
						decodeState.foregroundBandIndices.data() + offset,
						decodeState.backgroundIndices.data() + offset,
						right - left);
				}
			}
			else if constexpr (std::is_same_v<T, GrvPaletteFadeOutCommand>)
			{
				decodeState.foregroundBandIndices.assign(kVideoHeight * kCanvasWidth, 0);
				decodeState.foregroundActive = true;
			}
			else if constexpr (std::is_same_v<T, GrvPrintCommand>)
				contextReliable = false; // Text composition is performed during playback.
			else if constexpr (std::is_same_v<T, GrvPaletteMergeOnceCommand>)
				decodeState.paletteMergeOnce = true;
		}, command);
	};

	if (!transition.commands.empty())
		for (const auto &command : transition.commands)
			process(command);
	else
		for (const auto &video : transition.videos)
			process(GrvPresentationCommand{video});

	const double seconds = std::chrono::duration<double>(
		std::chrono::steady_clock::now() - started).count();
	consoleLogf("ENGINE",
		"intro preload complete: videos={} decoded={:.1f} MiB elapsed={:.3f}s",
		prepared.size(), static_cast<double>(decodedBytes) / (1024.0 * 1024.0),
		seconds);
	return prepared;
}

static void startPendingGrvBackgroundSong()
{
	if (pendingGrvBackgroundSong.empty())
		return;
	// A foreground PLAYSONG owns the device until it ends. An already-looping
	// background song, however, is replaced when GRV selects a new background.
	if (state.music_playing)
	{
		if (activeGrvBackgroundSong.empty() ||
			activeGrvBackgroundSong == pendingGrvBackgroundSong)
			return;
	}
	activeGrvBackgroundSong = pendingGrvBackgroundSong;
	xmiPlay(activeGrvBackgroundSong, false, true);
}

//
// Lookup table for named actions
//
static std::unordered_map<std::string, std::function<void()>> action_map = {
	{"raycast", initRaycaster}};

////////////////////////////////////////////////////////////////////////
// Utility Functions
////////////////////////////////////////////////////////////////////////

//
// Parse animation token (room:view;mods)
//
static std::tuple<std::string, std::string, bool, std::string> parseToken(std::string_view token)
{
	std::string room, view, action;
	bool is_static = false;

	if (auto colon = token.find(':'); colon != std::string_view::npos)
	{
		room = token.substr(0, colon);
		token.remove_prefix(colon + 1);
	}

	if (auto semi = token.find(';'); semi != std::string_view::npos)
	{
		action = std::string(token.substr(semi + 1));
		is_static = action.find("static") != std::string_view::npos;
		token = token.substr(0, semi);
	}

	view = token;
	return {room, view, is_static, action};
}

//
// Load a transient VDX independently of the current view's VDX.
// This is critical: using getOrLoadVDX for transients would evict the
// current VDX and leave the main view without assets after the transient ends.
//
static std::unique_ptr<VDXFile> loadTransientVDX(const std::string &name)
{
	auto result = loadSingleVDX(state.current_room, name);
	if (!result)
		throw std::runtime_error(result.error());

	auto vdx = std::make_unique<VDXFile>(std::move(*result));
	vdx->preferIndexed = true;
	parseVDXChunks(*vdx);
	vdx->parsed = true;
	return vdx;
}

//
// Setup VDX and view
//
static void setupView(const std::string &view_name, bool is_static, auto now)
{
	consoleLogf("ENGINE", "setup view room={} view={} static={}",
		state.current_room, view_name, is_static);
	getOrLoadVDX(view_name); // Sets state.currentVDX internally
	if (!state.currentVDX->parsed)
	{
		parseVDXChunks(*state.currentVDX);
		state.currentVDX->parsed = true;
	}
	state.animation.totalFrames = state.currentVDX->frameData.size();
	state.frameTiming.currentFPS = vdxPlaybackRate(*state.currentVDX);
	state.currentFrameIndex = is_static ? (state.animation.totalFrames ? state.animation.totalFrames - 1 : 0) : 0;
	state.animation.isPlaying = !is_static && state.animation.totalFrames > 0;
	state.animation.lastFrameTime = now;
	state.previous_view = state.current_view;
	state.grvForegroundActive = false;
	state.frameTiming.dirtyFrame = true;
    if (state.animation_queue_index + 1 < state.animation_sequence.size() && config.value("navigationPrefetch", true))
    {
        const auto [room, nextView, nextStatic, action] =
            parseToken(state.animation_sequence[state.animation_queue_index + 1]);
        if (!nextView.empty()) prefetchVDX(room.empty() ? state.current_room : room, nextView);
    }
}

/*
===============================================================================
Function Name: viewHandler

Description:
		- Renders a frame if enough time has passed since the last render.
		- If `force` is true, it will render immediately regardless of timing.
		- Handles transient animations and view changes.
===============================================================================
*/
void viewHandler()
{
	startPendingGrvBackgroundSong();

	if (state.raycast.enabled)
	{
		updateRaycasterMovement();
		const auto &player = state.raycast.player;
		if (!gameConsoleActive() && atCryptExit(player.x, player.y) && exitBasementToCrypt())
			return;
		updateRaycastGhost();
		return;
	}

	auto now = std::chrono::steady_clock::now();

	// Transient animation  // COMPLETED: Full transients handling (load/unload symmetric to main)
	if (!state.transient_animation_name.empty() && state.transient_animation.isPlaying)
	{
		if (!state.transientVDX || state.transientVDX->filename != state.transient_animation_name)
		{
			state.transientVDX = loadTransientVDX(state.transient_animation_name);
			state.transient_frame_index = 0;
			state.transient_animation.totalFrames = state.transientVDX->frameData.size();
			state.frameTiming.dirtyFrame = true;
		}
		if (state.transient_animation.totalFrames == 0)
		{
			state.transient_animation.isPlaying = false;
			state.transientVDX.reset();
			state.transient_animation_name.clear();
			state.frameTiming.dirtyFrame = true;
			return;
		}

		if (now - state.transient_animation.lastFrameTime >= state.transient_animation.getFrameDuration(state.frameTiming.currentFPS))
		{
			if (++state.transient_frame_index >= state.transient_animation.totalFrames)
			{
				consoleLogf("ENGINE", "transient complete: {}", state.transient_animation_name);
				state.transient_animation.isPlaying = false;
				state.transient_frame_index = state.transient_animation.totalFrames - 1;
				if (!state.current_song.empty() && !g_quitRequested)
					xmiPlay(state.current_song, false);

				state.transientVDX.reset();
				state.transient_animation_name.clear();
				state.frameTiming.dirtyFrame = true; // Ensure re-render after transient

				// CRITICAL: Ensure animation is stopped to allow hotspot interaction
				state.animation.isPlaying = false;
				forceUpdateCursor(); // CRITICAL: Force cursor system to recognize new hotspots
			}
			else
			{
				state.transient_animation.lastFrameTime += state.transient_animation.getFrameDuration(state.frameTiming.currentFPS);
				state.frameTiming.dirtyFrame = true;
			}
		}
		updateCursorAnimation();
		return;
	}

	// Load new view/sequence
	if (state.current_view != state.previous_view)
	{
		consoleLogf("ENGINE", "view change requested: room={} '{}' -> '{}'",
			state.current_room, state.previous_view, state.current_view);
		// Clear and parse sequence
		state.animation_sequence.clear();
		std::string_view seq{state.current_view};
		for (size_t pos = 0; pos < seq.size();)
		{
			size_t next = seq.find(',', pos);
			auto part = seq.substr(pos, next == std::string_view::npos ? seq.size() - pos : next - pos);
			if (!part.empty())
				state.animation_sequence.emplace_back(part);
			if (next == std::string_view::npos)
				break;
			pos = next + 1;
		}
		state.animation_queue_index = 0;

		// Setup first token
		if (!state.animation_sequence.empty())
		{
			auto [room, view, is_static, action] = parseToken(state.animation_sequence[0]);
			if (!room.empty() && state.current_room != room)
			{
				if (state.currentVDX)
					unloadVDX(state.currentVDX->filename);
			state.transientVDX.reset(); // Unload transient on room change
				state.current_room = room;
				state.previous_room = room;
				state.animation.reset();
			}
			state.current_view = view;
			setupView(view, is_static, now);
			state.pending_action = nullptr;
			if (!action.empty())
			{
				if (auto it = action_map.find(action); it != action_map.end())
					state.pending_action = it->second;
			}

			// If this is a single static view, complete the setup to prevent reloads
			if (state.animation_queue_index == 0 && state.animation_sequence.size() == 1 && is_static)
			{
				// Sequence complete for static
				auto [_, view_complete, __, ___] = parseToken(state.animation_sequence.back());
				state.current_view = view_complete + ";static";
				state.previous_view = state.current_view;
				state.animation_sequence.clear();
				state.animation_queue_index = 0;
				// No additional setup needed
			}
		}
	}

	// Update animation
	if (state.animation.isPlaying && state.currentVDX &&
		now - state.animation.lastFrameTime >= state.animation.getFrameDuration(state.frameTiming.currentFPS))
	{
		if (++state.currentFrameIndex >= state.animation.totalFrames)
		{
			consoleLogf("ENGINE", "animation complete: room={} view={} frames={}",
				state.current_room, state.current_view, state.animation.totalFrames);
			state.animation.isPlaying = false;
			state.currentFrameIndex = state.animation.totalFrames - 1;

			if (state.pending_action)
			{
				auto action = std::move(state.pending_action);
				state.pending_action = nullptr;
				action();
				if (state.raycast.enabled)
					return;
			}

			if (state.animation_queue_index < state.animation_sequence.size() - 1)
			{
				// Next in sequence
				auto [room, view, is_static, action] = parseToken(state.animation_sequence[++state.animation_queue_index]);
				if (!room.empty() && state.current_room != room)
				{
					if (state.currentVDX)
						unloadVDX(state.currentVDX->filename);
				state.transientVDX.reset();
					state.current_room = room;
					state.previous_room = room;
					state.animation.reset();
				}
				// Unload previous VDX before loading next
				if (state.currentVDX)
					unloadVDX(state.currentVDX->filename);
				state.current_view = view;
				setupView(view, is_static, now);
				state.pending_action = nullptr;
				if (!action.empty())
				{
					if (auto it = action_map.find(action); it != action_map.end())
						state.pending_action = it->second;
				}
			}
			else
			{
				// Sequence complete
				auto [_, view, __, ___] = parseToken(state.animation_sequence.back());
				state.current_view = view + ";static";
				state.previous_view = state.current_view;

				// Unload previous sequence VDX if not current  // FIXED: Moved loop BEFORE clear() to fix empty loop bug
				for (size_t i = 0; i < state.animation_sequence.size() - 1; ++i)
				{
					auto [room_i, view_i, is_static_i, action_i] = parseToken(state.animation_sequence[i]);
					if (view_i != view)
						unloadVDX(view_i); // Safe if not loaded
				}

				state.animation_sequence.clear();
				state.animation_queue_index = 0;
				setupView(view, true, now);
				forceUpdateCursor();
			}
		}
		else
		{
			state.animation.lastFrameTime += state.animation.getFrameDuration(state.frameTiming.currentFPS);
			state.frameTiming.dirtyFrame = true;
		}
	}

	updateCursorAnimation();
}

/*
===============================================================================
Function Name: maybeRenderFrame

Description:
		- Renders a frame if enough time has passed since the last render.
		- If `force` is true, it will render immediately regardless of timing.

Parameters:
		- force: If true, forces a render regardless of timing.
		  If false, waits for the appropriate frame duration.
===============================================================================
*/
void maybeRenderFrame(bool force, bool eventIdle)
{
	using namespace std::chrono;

	// Never render once shutdown has begun — the window (and its Vulkan
	// surface) may already be destroyed.
	if (g_quitRequested)
		return;

	const auto minDuration = microseconds(
		static_cast<long long>(1000000.0 / (std::max)(1, getDisplayRefreshRate())));
	const auto now = steady_clock::now();
	const auto elapsed = now - state.frameTiming.lastRenderTime;

	auto waitUntil = [&](auto duration) {
#ifdef _WIN32
		const auto remaining = duration_cast<milliseconds>(duration - elapsed);
		MsgWaitForMultipleObjects(
			0, nullptr, FALSE,
			static_cast<DWORD>((std::max)(
				static_cast<long long>(remaining.count()), 0LL)),
			QS_ALLINPUT);
#else
		std::this_thread::sleep_for(duration - elapsed);
#endif
	};
	if (!force && state.raycast.enabled && !state.frameTiming.dirtyFrame && !raycastIntroActive())
	{
#ifdef _WIN32
		const auto idleWait = duration_cast<milliseconds>(minDuration);
		MsgWaitForMultipleObjects(0, nullptr, FALSE,
			static_cast<DWORD>(std::max<long long>(1, idleWait.count())), QS_ALLINPUT);
#endif
		return;
	}
	if (!force && elapsed < minDuration)
	{
		waitUntil(minDuration);
		return;
	}
	if (!force && !state.frameTiming.dirtyFrame && !state.raycast.enabled)
	{
#ifdef _WIN32
		const bool awaitingBackground = !pendingGrvBackgroundSong.empty() &&
			(activeGrvBackgroundSong != pendingGrvBackgroundSong || !state.music_playing);
		const bool needsClock = state.animation.isPlaying || state.transient_animation.isPlaying ||
			state.pcm_playing || grvPaletteFadeActive || awaitingBackground;
        const DWORD timeout = eventIdle && !needsClock ? INFINITE
            : static_cast<DWORD>((std::max)(1LL, duration_cast<milliseconds>(minDuration).count()));
		MsgWaitForMultipleObjects(0, nullptr, FALSE, timeout, QS_ALLINPUT);
#else
		std::this_thread::sleep_for(minDuration);
#endif
		return;
	}

	const auto renderStart = steady_clock::now();
	// Clear before rendering so a failed upload or rebuilt swapchain can request
	// another attempt even when the scene itself remains static.
	state.frameTiming.dirtyFrame = false;
	renderFrame();
	const auto renderEnd = steady_clock::now();
	if (state.frameTiming.fpsWindowStart.time_since_epoch().count() == 0)
		state.frameTiming.fpsWindowStart = renderStart;
	++state.frameTiming.measuredFrameCount;
	state.frameTiming.measuredRenderSeconds += duration<double>(renderEnd - renderStart).count();
	const double fpsWindowSeconds = duration<double>(renderEnd - state.frameTiming.fpsWindowStart).count();
	if (fpsWindowSeconds >= 0.5)
	{
		if (state.frameTiming.measuredRenderSeconds > 0.0)
			state.frameTiming.measuredFPS =
				state.frameTiming.measuredFrameCount / state.frameTiming.measuredRenderSeconds;
		state.frameTiming.measuredFrameCount = 0;
		state.frameTiming.measuredRenderSeconds = 0.0;
		state.frameTiming.fpsWindowStart = renderEnd;
	}
	state.frameTiming.lastRenderTime = renderStart;
}

/*
===============================================================================
Function Name: playIntroVideos

Description:
		- Plays the two logo cutscenes (Virgin / Trilobyte).
		- These only run when starting a new game; they are no longer
		  part of the boot sequence.
===============================================================================
*/
static void playIntroVideos()
{
	const auto vielogo = assetPath("Vielogo.vdx");
	std::ifstream file(vielogo, std::ios::binary);
	if (file)
	{
		try
		{
			auto buffer = readBinaryFile(vielogo);
			VDXFile vdx = parseVDXFile(vielogo.string(), std::move(buffer));
			parseVDXChunks(vdx);
			vdxPlay(vielogo.string(), &vdx);
		}
		catch (const std::exception &e)
		{
			std::println(stderr, "WARNING: Failed to play Vielogo.vdx: {}", e.what());
		}
	}
	if (!g_quitRequested)
	{
		const auto trilogo = assetPath("TRILOGO.VDX");
		if (std::filesystem::exists(trilogo))
		{
			try
			{
				vdxPlay(trilogo.string());
			}
			catch (const std::exception &e)
			{
				std::println(stderr, "WARNING: Failed to play TRILOGO.VDX: {}", e.what());
			}
		}
	}
}

/*
===============================================================================
Function Name: enterFoyer

Description:
	- Leaves the boot main menu and enters the main foyer
	  (FH:f_1fb, the held frame at SCRIPT.GRV input loop 04FD).
===============================================================================
*/
static void enterFoyer()
{
	state.mainMenu.active = false;
	setGameplayMusicMix(true);
	state.current_view = "FH:f_1fb;static";
	state.animation_sequence.clear();
	viewHandler();
	maybeRenderFrame(true);
	forceUpdateCursor();
}

/*
===============================================================================
Function Name: startNewGame

Description:
		- Starts a new game: logo cutscenes, then the main foyer.
		- Invoked by the new-game branch target read from SCRIPT.GRV.
===============================================================================
*/
void startNewGame()
{
	pendingBasementPose.reset();
	state.mainMenu.active = false;
	setGameplayMusicMix(true);
	// Keep the pointer hidden for the entire scripted intro, including the
	// short gaps between blocking VDX files and GRV sleep/music commands. The
	// ordinary animation flags briefly restore between files and otherwise let
	// hotspot cursors (pyramids, hands, etc.) leak onto the presentation.
	struct IntroCursorGuard
	{
		IntroCursorGuard()
		{
			state.introSequencePlaying = true;
#ifdef _WIN32
			SetCursor(getCurrentCursor());
#endif
		}
		~IntroCursorGuard()
		{
			state.introSequencePlaying = false;
			forceUpdateCursor();
#ifdef _WIN32
			SetCursor(getCurrentCursor());
#endif
		}
	} introCursorGuard;
	if (grvRuntime)
	{
		const auto transition = grvRuntime->follow(0x03E8);
		if (transition)
		{
			// SCRIPT.GRV owns the complete logo, story-book, mansion-entry, and
			// foyer sequence. Present its commands in order instead of discarding
			// them after advancing the VM to the foyer input loop.
			// Decode the bounded transition on a worker while the loose logo and
			// intentional black-screen delays are playing. All dependent palette,
			// foreground, and background state is simulated from this immutable
			// snapshot, so playback can consume ready frames without changing VM
			// ordering or normal room-cache behavior.
			auto preloadFuture = std::async(std::launch::async,
				[preloadTransition = *transition,
				 preloadState = captureGrvPreloadState()]() mutable
				{
					return preloadGrvTransition(
						std::move(preloadTransition), std::move(preloadState));
				});
			applyGrvTransition(*transition, false, &preloadFuture);
			return;
		}
		std::println(stderr, "WARNING: Cannot enter first GRV game loop: {}", transition.error());
	}
	// Compatibility fallback for an unavailable or malformed SCRIPT.GRV.
	playIntroVideos();
	if (g_quitRequested)
		return;
	enterFoyer();
}

static bool playGrvVideo(
	const GrvVideoCommand &command,
	bool startPreparedMusicAtFrameZero = false,
	PreparedGrvVideo *prepared = nullptr)
{
	if (!grvRuntime || !command.ref)
		return false;
	const auto resource = grvRuntime->resolve(command.ref);
	if (!resource)
	{
		std::println(stderr, "WARNING: Unresolved GRV video ref 0x{:04X}", command.ref);
		return false;
	}
	std::unique_ptr<VDXFile> loaded;
	if (prepared && prepared->file)
	{
		loaded = std::move(prepared->file);
		consoleLogf("ENGINE", "using prepared GRV source {} / {}",
			resource->archive, resource->name());
	}
	else
	{
		if (prepared && !prepared->error.empty())
			consoleLogf("ENGINE",
				"predecode unavailable for {} / {}: {}; decoding on demand",
				resource->archive, resource->name(), prepared->error);
		auto onDemand = loadSingleVDX(
			std::string(resource->archive), resource->stem());
		if (onDemand)
			loaded = std::make_unique<VDXFile>(std::move(*onDemand));
		else
		{
			std::println(stderr, "WARNING: Cannot load GRV video 0x{:04X}: {}",
				command.ref, onDemand.error());
			return false;
		}
	}
	if (!loaded)
	{
		std::println(stderr, "WARNING: Cannot load GRV video 0x{:04X}",
			command.ref);
		return false;
	}
	const uint16_t effectiveFlags = effectiveGrvVideoFlags(
		command.flags, previousGrvVideoWasForegroundStill);
	consoleLogf("ENGINE",
		"GRV video request ref=0x{:04X} flags=0x{:04X} effective=0x{:04X} rate={}",
		command.ref, command.flags, effectiveFlags, command.rateOverride);
	try
	{
		if (!loaded->parsed)
		{
			if (state.grvForegroundIndices.size() != kCanvasWidth * kCanvasHeight)
				state.grvForegroundIndices.assign(kCanvasWidth * kCanvasHeight, 0);
			const auto foregroundBand = std::span<const uint8_t>{
				state.grvForegroundIndices}.subspan(
					kVideoTop * kCanvasWidth, kCanvasWidth * kVideoHeight);
			VDXDecodeContext context{
				.background = state.grvBackgroundFrame,
				.backgroundIndices = state.grvBackgroundIndices,
				.foregroundIndices = foregroundBand,
				.palette = state.grvPalette,
				.mergePaletteOnce = pendingGrvPaletteMerge};
			loaded->preferIndexed = true;
			if ((effectiveFlags & (1u << 1)) == 0 && config.value("streamingVideo", true))
			{
				loaded->playbackFlags = effectiveFlags;
				loaded->streamContext = captureVDXDecodeContext(context);
				loaded->streamOnPlay = true;
			}
			else
			{
				parseVDXChunks(*loaded, context, effectiveFlags);
				loaded->parsed = true;
			}
		}
		if (loaded->paletteMergeConsumed)
			pendingGrvPaletteMerge = false;
		if (command.rateOverride)
			loaded->rateOverride = command.rateOverride;

		if ((effectiveFlags & (1u << 1)) != 0)
		{
			// VIDEO_TRANSITION_REF is a one-frame foreground/matte operation.
			// It must not replace the held room background or current view.
			if (!loaded->frameIndices.empty() &&
				loaded->frameIndices.front()->size() == kCanvasWidth * kVideoHeight)
			{
				std::memcpy(
					state.grvForegroundIndices.data() + kVideoTop * kCanvasWidth,
					loaded->frameIndices.front()->data(),
					loaded->frameIndices.front()->size());
				resizeAndMaterializeFrame(state.grvForegroundIndices,
					state.grvPalette, state.grvForegroundFrame);
			}
			return true;
		}
		consoleLogf("ENGINE", "GRV video decoded {} / {} frames={} audio={} bytes",
			resource->archive, resource->name(), loaded->frameData.size(), loaded->audioData.size());

		// VIDEOREF is a blocking VM opcode: render every frame (and its
		// interleaved PCM stream) before the interpreter's next command becomes
		// visible. The decoded last frame then becomes the persistent backdrop
		// for BF5 delta overlays.
		state.grvForegroundActive = true;
		grvVideoPlayback = true;
		const bool driverPreparationMode =
			state.music_mode == "general" ||
			state.music_mode == "wavetable" ||
			state.music_mode == "opl3" ||
			state.music_mode == "opl2" ||
			state.music_mode == "opl" ||
			state.music_mode == "dual_opl2";
		if (startPreparedMusicAtFrameZero && driverPreparationMode)
		{
			// SCRIPT.GRV subroutine 02F1 uses rolmid.vdx for Roland MT-32
			// initialization (PCs 0309-0311) and genmid.vdx for General MIDI
			// (PCs 02F7-0302). Present that native feedback while retaining v64's
			// existing deferred, sample-zero-exact soundfont/MIDI warm-up barrier.
			const std::string preparationName =
				state.music_mode == "general" ? "genmid" : "rolmid";
			auto preparation = loadSingleVDX("INTRO", preparationName);
			musicBeginPrepared();
			if (preparation)
			{
				consoleLogf("MUSIC",
					"native MIDI preparation screen INTRO/{}.vdx (SCRIPT.GRV 02F1)",
					preparationName);
				vdxPlayUntil("INTRO/" + preparationName + ".vdx", &*preparation,
					[] { return musicPreparedStarted(); });
			}
			else
				consoleLogf("MUSIC", "cannot load native preparation screen: {}",
					preparation.error());
			musicWaitPreparedStarted();
			grvHoldBlackFrame = false;
			vdxPlay(std::string(resource->name()), &*loaded, false);
		}
		else
		{
			grvHoldBlackFrame = false;
			vdxPlay(std::string(resource->name()), &*loaded,
				startPreparedMusicAtFrameZero);
		}
		grvVideoPlayback = false;
		if (loaded->paletteMergeConsumed) pendingGrvPaletteMerge = false;

		if (!loaded->frameData.empty())
		{
			const size_t persistentFrame =
				(effectiveFlags & (1u << 8)) != 0
					? 0 : loaded->frameData.size() - 1;
			const auto persistentPixels = vdxFramePixels(*loaded, persistentFrame);
			state.grvBackgroundFrame.assign(persistentPixels.begin(), persistentPixels.end());
			if (persistentFrame < loaded->frameIndices.size())
				state.grvBackgroundIndices = *loaded->frameIndices[persistentFrame];
			else
				state.grvBackgroundIndices.clear();
			state.grvPalette = vdxFramePalette(*loaded, persistentFrame);
			// Only the persistent plate survives VIDEOREF. Release movie frames,
			// compressed source and audio instead of parking the whole clip here.
			auto plate = std::make_unique<VDXFile>();
			plate->filename = loaded->filename;
			plate->width = loaded->width;
			plate->height = loaded->height;
			plate->frameRate = loaded->frameRate;
			plate->palette = state.grvPalette;
			plate->parsed = true;
			plate->preferIndexed = loaded->preferIndexed;
			plate->frameData.push_back(loaded->frameData[persistentFrame]);
			if (persistentFrame < loaded->frameIndices.size())
				plate->frameIndices.push_back(loaded->frameIndices[persistentFrame]);
			plate->framePalettes.push_back(state.grvPalette);
			state.currentVDX = std::move(plate);
			state.current_room = std::string(resource->archive);
			state.previous_room = state.current_room;
			state.current_view = resource->stem() + ";static";
			state.previous_view = state.current_view;
			state.currentFrameIndex = 0;
			state.animation.isPlaying = false;
			state.animation.totalFrames = state.currentVDX->frameData.size();
			state.animation_sequence.clear();
			// Playback leaves its final background frame on the display while
			// retaining the independently managed foreground matte. Conflating
			// those two native surfaces here caused flag-7 puzzle animations to
			// copy the old sprite back over their erase pixels (duplicate grates,
			// and the same first-click reveal seen by the library telescope).
			state.grvForegroundActive = false;
			state.frameTiming.dirtyFrame = true;
		}
		return true;
	}
	catch (const std::exception &error)
	{
		grvVideoPlayback = false;
		std::println(stderr, "WARNING: Cannot decode/play GRV video 0x{:04X}: {}",
			command.ref, error.what());
		return false;
	}
}

static bool isGrateRaycasterHandoff(const GrvVideoCommand &command)
{
	if (!grvRuntime || !config.value("raycastDungeon", true) || !grvRuntime->inChildScript())
		return false;
	const auto variables = grvRuntime->variables();
	if (variables.size() <= 0x0f8 || variables[0x0f8] != 0x31)
		return false;
	const auto resource = grvRuntime->resolve(command.ref);
	return resource && resource->archive == "MC" &&
		resource->stem() == "mg_thru" && grvRuntime->mazeCryptExit().has_value();
}

static void fadeGrateTraversalToBlack()
{
	using namespace std::chrono_literals;
	constexpr unsigned fadeFrames = 18;
	for (unsigned frame = 1; frame <= fadeFrames && !g_quitRequested; ++frame)
	{
		grvPresentationLevel = static_cast<uint8_t>(
			255u * (fadeFrames - frame) / fadeFrames);
		state.frameTiming.dirtyFrame = true;
		maybeRenderFrame(true);
		if (!processEvents())
			break;
		std::this_thread::sleep_for(16ms);
	}
	grvPresentationLevel = 0xff;
	grvHoldBlackFrame = true;
	state.frameTiming.dirtyFrame = true;
	maybeRenderFrame(true);
}

// Called only for the two native intro commands following mg_thru in
// the current MAZE.GRV transition. Navigation videos remain replaced.
// Prepare the apparition once at its script cue. Stauf PCM uses the audio
// worker; ghost textures and PCM are extracted before the entity can spawn.
static void playRaycastIntroVideo(const GrvVideoCommand &command)
{
    if (command.ref==0x3c57)
    {
        ghostEntity.active=false;
        ghostEntity.asset.reset();
        ghostEntity.navigation={};
        ghostEntity.queued=true;
        ghostEntity.speechEnded.reset();
        ghostEntity.preparation=std::async(std::launch::async,prepareGhostAsset);
        return;
    }
    const auto resource=grvRuntime->resolve(command.ref);
    if (!resource) return;
    try
    {
        auto loaded=loadSingleVDX(std::string(resource->archive),resource->stem());
        if (!loaded) { consoleLog("ENGINE",loaded.error()); return; }
        if (!loaded->parsed) parseVDXChunks(*loaded);
        if (!loaded->audioData.empty())
            wavPlayAsync(std::make_shared<std::vector<uint8_t>>(std::move(loaded->audioData)));
    }
    catch (const std::exception &error) { consoleLog("ENGINE",error.what()); }
}

static void enterRaycasterAfterGrate()
{
	ghostEntity.queued=false;
	ghostEntity.active=false;
	ghostEntity.speechEnded.reset();
	consoleLog("ENGINE",
		"GRATE solved: mg_thru.vdx complete; fading into raycaster basement");
	fadeGrateTraversalToBlack();
	if (g_quitRequested)
		return;

	// Keep the MAZE.GRV runtime parked at its input loop. The raycaster replaces
	// its presentation and navigation, but the live runtime still owns the
	// original in-game menu reached by Escape.
	//
	// Music: do NOT stop the score here. The grate traversal is a continuous
	// scene transition into the basement; whatever background song MAZE.GRV had
	// looping should keep playing through the raycaster. Only foreground PCM is
	// silenced. (Reverts Codex's musicStop()+clear() that left the basement
	// silent.)
	state.mainMenu.active = false;
	state.introSequencePlaying = false;
	raycasterMenuOpen = false;
	grvGameMenuOpen = false;
	initRaycaster();
	if (pendingBasementPose)
	{
		const auto pose=*pendingBasementPose;
		pendingBasementPose.reset();
		const auto &map=*state.raycast.map;
		if (!map.empty() && !map[0].empty() &&
			pose.x>=0.0f && pose.y>=0.0f &&
			pose.y<static_cast<float>(map.size()) &&
			pose.x<static_cast<float>(map[0].size()))
		{
			const int cellX=static_cast<int>(std::floor(pose.x));
			const int cellY=static_cast<int>(std::floor(pose.y));
			if (cellX<static_cast<int>(map[cellY].size()) &&
			(map[cellY][cellX]==0 ||
			 (map[cellY][cellX]>=0xf0 && map[cellY][cellX]<=0xf3)))
			{
				state.raycast.player.x=pose.x;
				state.raycast.player.y=pose.y;
				state.raycast.player.angle=pose.angle;
				state.frameTiming.dirtyFrame=true;
			}
		}
	}
	grvHoldBlackFrame = false;
	state.frameTiming.dirtyFrame = true;
	maybeRenderFrame(true);
	forceUpdateCursor();
}

static bool exitBasementToCrypt()
{
	if (!grvRuntime || grvTransitionDepth || basementCapturePlaying)
		return false;
	const auto target = grvRuntime->mazeCryptExit();
	if (!target) return false;

	// Preserve the live parent, variables and call stack. A failed return
	// must leave the parked maze usable, including its Escape menu.
	auto next = *grvRuntime;
	auto transition = next.follow(*target);
	if (!transition)
	{
		consoleLogf("ENGINE", "Maze exit failed: {}", transition.error());
		return false;
	}
	*grvRuntime = std::move(next);
	ghostEntity = {};
	pendingBasementPose.reset();
	resetRaycastInput();
	wavStop();
	state.raycast.enabled = false;
	state.raycast.showMapOverlay = false;
	state.animation.reset();
	state.transient_animation.reset();
	state.transientVDX.reset();
	grvHoldBlackFrame = false;
	ShowCursor(TRUE);
	refreshRendererForCurrentMode();
	consoleLog("ENGINE", "Dungeon completed: returning to the scripted crypt");
	applyGrvTransition(*transition);
	return true;
}

static void ghostCaughtPlayer()
{
    ghostEntity.queued=false;
    pendingBasementPose.reset();
    // Capture only previews my.vdx. Only reaching the arch returns from MAZE.
    basementCapturePlaying=true;
    consoleLog("ENGINE","Ghost contact: death clip, then restart dungeon chase");
    resetRaycastInput();
    wavStop();
    state.raycast.enabled=false;
    ShowCursor(TRUE); // balance initRaycaster before restarting the chase
    raycasterMenuOpen=false; grvGameMenuOpen=false;
    state.animation.reset(); state.transient_animation.reset();
    state.transientVDX.reset();
    grvHoldBlackFrame=false;
    refreshRendererForCurrentMode();
    playGrvVideo(GrvVideoCommand{0x3c53,0,0});
    wavStop();
    if (!g_quitRequested)
    {
        initRaycaster();
        ghostEntity.navigation={};
        ghostEntity.elapsed=0;
        ghostEntity.queued=true;
        ghostEntity.speechEnded=std::chrono::steady_clock::now();
        grvHoldBlackFrame=false;
        state.frameTiming.dirtyFrame=true;
        forceUpdateCursor();
    }
    basementCapturePlaying=false;
}

static void applyGrvTransition(
	const GrvTransition &transition,
	bool synchronizeMusicWithFirstVideo,
	std::future<PreparedGrvVideos> *preloadFuture)
{
	struct TransitionScope
	{
		TransitionScope() { ++grvTransitionDepth; }
		~TransitionScope() { --grvTransitionDepth; }
	} transitionScope;
	// VIDEOREF blocks the outer loop, so update the mix before any dialogue
	// starts (including LOADGAME directly from the title screen).
	syncSceneMusicMix();
	consoleLogf("ENGINE", "apply GRV transition commands={} videos={} ended={}",
		transition.commands.size(), transition.videos.size(), transition.ended);
	bool preparedMusicReleased = false;
	bool basementIntro = false;
	std::optional<PreparedGrvVideos> preloadedVideos;
	bool preloadFailed = false;
	size_t videoIndex = 0;
	auto apply = [&](const GrvPresentationCommand &command)
	{
		if (g_quitRequested)
			return;
		if (state.raycast.enabled)
		{
			if (basementIntro)
				if (const auto *video = std::get_if<GrvVideoCommand>(&command);
					video && (video->ref == 0x5037 || video->ref == 0x3c57))
					playRaycastIntroVideo(*video);
			return;
		}
		std::visit([&](const auto &value)
		{
			using T = std::decay_t<decltype(value)>;
			if constexpr (std::is_same_v<T, GrvVideoCommand>)
			{
				const bool grateRaycasterHandoff =
					isGrateRaycasterHandoff(value);
				if (preloadFuture && !preloadedVideos && !preloadFailed)
				{
					const auto waitStarted = std::chrono::steady_clock::now();
					try
					{
						preloadedVideos.emplace(preloadFuture->get());
						consoleLogf("ENGINE",
							"intro preload handoff wait={:.3f}s",
							std::chrono::duration<double>(
								std::chrono::steady_clock::now() - waitStarted).count());
					}
					catch (const std::exception &error)
					{
						preloadFailed = true;
						consoleLogf("ENGINE", "intro preload failed: {}", error.what());
					}
				}
				PreparedGrvVideo *preparedVideo = nullptr;
				if (preloadedVideos && videoIndex < preloadedVideos->size())
					preparedVideo = &(*preloadedVideos)[videoIndex];
				++videoIndex;
				const bool blockingVideo = (value.flags & (1u << 1)) == 0;
				const bool releaseMusic = synchronizeMusicWithFirstVideo &&
					!preparedMusicReleased && blockingVideo;
				if (playGrvVideo(value, releaseMusic, preparedVideo))
				{
					if (releaseMusic)
						preparedMusicReleased = true;
					if (grateRaycasterHandoff && !g_quitRequested)
					{
						enterRaycasterAfterGrate();
						basementIntro = state.raycast.enabled;
					}
				}
			}
			else if constexpr (std::is_same_v<T, GrvCopyBackgroundCommand>)
				snapshotGrvDisplayToBackground();
			else if constexpr (std::is_same_v<T, GrvCopyRectCommand>)
				copyGrvBackgroundRectangleToForeground(value);
			else if constexpr (std::is_same_v<T, GrvPrintCommand>)
				printGrvString(value);
			else if constexpr (std::is_same_v<T, GrvPaletteFadeOutCommand>)
				fadeOutGrvPaletteAndClear();
			else if constexpr (std::is_same_v<T, GrvSleepCommand>)
			{
				maybeRenderFrame(true);
				const auto deadline = std::chrono::steady_clock::now() +
					std::chrono::milliseconds(value.ticks * 3u);
				while (!g_quitRequested &&
					std::chrono::steady_clock::now() < deadline)
				{
					if (!processEvents())
						break;
					maybeRenderFrame();
					const auto remaining = deadline -
						std::chrono::steady_clock::now();
					if (remaining > std::chrono::milliseconds(1))
					{
						const auto maximumSlice =
							std::chrono::duration_cast<
								std::chrono::steady_clock::duration>(
									std::chrono::milliseconds(5));
						std::this_thread::sleep_for(
							(std::min)(remaining, maximumSlice));
					}
				}
			}
			else if constexpr (std::is_same_v<T, GrvPlaySongCommand>)
			{
				if (grvRuntime)
					if (const auto song = grvRuntime->resolve(value.ref))
					{
						activeGrvBackgroundSong.clear();
						if (synchronizeMusicWithFirstVideo)
							xmiPrepare(song->stem(), false, false);
						else
							xmiPlay(song->stem(), false, false);
					}
			}
			else if constexpr (std::is_same_v<T, GrvSetBackgroundSongCommand>)
			{
				if (grvRuntime)
					if (const auto song = grvRuntime->resolve(value.ref))
						pendingGrvBackgroundSong = song->stem();
			}
			else if constexpr (std::is_same_v<T, GrvPlayCdCommand>)
			{
				// Original CD track 1 is the data track. Modern GOG/Steam rips omit
				// it, so PLAYCD 02 maps to track1.ogg, 03 to track2.ogg, etc.
				// Win32 also consumes the loose Vielogo movie once before it
				// re-executes the first PLAYCD 02 request.
				if (value.selection == 0x02 && !optionalVielogoPlayed)
				{
					optionalVielogoPlayed = true;
					// PALFADEOUT precedes this path in SCRIPT.GRV. Keep that black
					// presentation through the intentional post-logo delay instead
					// of briefly restoring the held main-menu framebuffer.
					grvHoldBlackFrame = true;
					// Stop the menu/background score before entering the blocking loose
					// movie. Leaving this until after vdxPlay made Start New appear stuck
					// on the menu while two audio paths continued underneath it.
					musicStop();
					const auto logo = assetPath("Vielogo.vdx");
					if (std::filesystem::exists(logo))
					{
						consoleLogf("REDBOOK",
							"PLAYCD 02 native prelude: playing {} before track1.ogg",
							logo.string());
						grvVideoPlayback = true;
						try
						{
							vdxPlay(logo.string());
						}
						catch (...)
						{
							grvVideoPlayback = false;
							throw;
						}
						grvVideoPlayback = false;
						if (g_quitRequested)
							return;
					}
					else
						consoleLogf("REDBOOK", "optional PLAYCD prelude not found: {}",
							logo.string());
				}

				musicStop();
				if (value.selection == 0x62)
				{
					if (activeRedbookSelection == 0x03)
					{
						consoleLog("REDBOOK",
							"PLAYCD 62 stopping active selection 03 immediately");
						redbookStop();
					}
					else
					{
						consoleLogf("REDBOOK",
							"PLAYCD 62 waiting for selection {:02X} to finish naturally",
							activeRedbookSelection);
						while (redbookIsActive() && !g_quitRequested)
						{
							if (!processEvents())
								break;
							maybeRenderFrame();
						}
						redbookStop();
					}
					activeRedbookSelection = 0;
					return;
				}
				const unsigned trackNumber = redbookOggTrackNumber(value.selection);
				if (!trackNumber)
				{
					redbookStop();
					activeRedbookSelection = 0;
				}
				else
				{
					const auto track = assetPath(std::format("track{}.ogg", trackNumber));
					if (redbookPlayOgg(track))
						activeRedbookSelection = value.selection;
					else
					{
						activeRedbookSelection = 0;
						std::println(stderr, "WARNING: PLAYCD {:02X} cannot play {}",
							value.selection, track.string());
					}
				}
			}
			else if constexpr (std::is_same_v<T, GrvPaletteMergeOnceCommand>)
				pendingGrvPaletteMerge = true;
		}, command);
	};
	if (!transition.commands.empty())
	{
		for (const auto &command : transition.commands)
			apply(command);
	}
	else
	{
		for (const auto &video : transition.videos)
			apply(GrvPresentationCommand{video});
	}
	if (synchronizeMusicWithFirstVideo && !preparedMusicReleased)
	{
		// A malformed boot transition might omit VIDEOREF. Never leave its prepared
		// song parked indefinitely if that happens.
		musicStartPrepared();
	}
	if (transition.ended)
	{
		PostQuitMessage(0);
		return;
	}
	startPendingGrvBackgroundSong();
	maybeRenderFrame(true);
	forceUpdateCursor();
}

bool initializeGrvMainMenu()
{
	previousGrvVideoWasForegroundStill = false;
	setGameplayMusicMix(false);
	CellPuzzle::Flavor microscopeFlavor = CellPuzzle::Flavor::Dos;
	const auto policy = config.find("grvMicroscopePolicy");
	if (policy != config.end())
	{
		if (!policy->is_string() ||
			(*policy != "dos" && *policy != "windows"))
		{
			std::println(stderr,
				"WARNING: grvMicroscopePolicy must be dos or windows");
			return false;
		}
		if (*policy == "windows") microscopeFlavor = CellPuzzle::Flavor::Windows;
	}
	consoleLogf("GRV", "microscope policy: {}",
		microscopeFlavor == CellPuzzle::Flavor::Windows ? "windows" : "dos");
	// Original logical geometry feeds the unchanged responsive window transform.
	GrvHotspotConvention hotspotConvention = GrvHotspotConvention::Dos;
	const auto hotspotPolicy = config.find("grvHotspotPolicy");
	if (hotspotPolicy != config.end())
	{
		if (!hotspotPolicy->is_string() ||
			(*hotspotPolicy != "dos" && *hotspotPolicy != "windows"))
		{
			std::println(stderr, "WARNING: grvHotspotPolicy must be dos or windows");
			return false;
		}
		if (*hotspotPolicy == "windows") hotspotConvention = GrvHotspotConvention::Windows;
	}
	consoleLogf("GRV", "hotspot policy: {}",
		hotspotConvention == GrvHotspotConvention::Windows ? "windows" : "dos");
	auto runtime = GrvRuntime::load(assetPath("SCRIPT.GRV"), assetRoot(),
		GrvSaveConvention::Auto, microscopeFlavor, hotspotConvention);
	if (!runtime)
	{
		std::println(stderr, "WARNING: {}", runtime.error());
		return false;
	}
	grvRuntime.emplace(std::move(*runtime));
	grvRuntime->setSaveObserver(observeNativeSave);
	const auto boot = grvRuntime->boot();
	if (!boot)
	{
		std::println(stderr, "WARNING: {}", boot.error());
		grvRuntime.reset();
		return false;
	}

	if (boot->transition.videos.empty())
	{
		std::println(stderr, "WARNING: SCRIPT.GRV boot emitted no VIDEOREF commands");
		grvRuntime.reset();
		return false;
	}
	state.mainMenu.active = true;
	applyGrvTransition(boot->transition, true);
	return true;
}

bool grvInputActive()
{
	return grvRuntime && grvRuntime->activeLoop() != 0;
}

namespace
{
constexpr uint16_t kGrvGameMenuEntry = 0x17AB;
constexpr uint16_t kGrvGameMenuLoop = 0x17D4;
constexpr uint16_t kGrvGameMenuResume = 0x1C55;

// The menu routes both Resume and LOADGAME through the same room table.
// Retain the original transition if an unfamiliar script cannot re-enter MAZE.
static bool restoreMazeAfterMenu(GrvTransition &transition, bool resume)
{
	if (!resume && !pendingBasementPose) return false;
	if (grvRuntime->mazeCryptExit()) return true;
	if (auto maze = grvRuntime->resumeSolvedMaze())
	{
		transition = std::move(*maze);
		return true;
	}
	pendingBasementPose.reset();
	raycasterMenuOpen = false;
	return false;
}

void resumeParkedRaycaster()
{
	// The menu already restored MAZE. Suppress the 2D intro and retain
	// the player's exact pose and the paused chase.
	consoleLog("INPUT", "GRV menu Resume returning to parked raycaster");
	musicStop();
	redbookStop();
	wavStop();
	pendingGrvBackgroundSong.clear();
	activeGrvBackgroundSong.clear();
	activeRedbookSelection = 0;
	grvGameMenuOpen = false;
	raycasterMenuOpen = false;
	state.raycast.enabled = true;
	ghostEntity.updated=std::chrono::steady_clock::now();
	state.mainMenu.active = false;
	state.animation.reset();
	state.transient_animation.reset();
	state.transientVDX.reset();
	setGameplayMusicMix(true);
#ifdef _WIN32
	ShowCursor(FALSE);
#endif
	refreshRendererForCurrentMode();
	state.frameTiming.dirtyFrame = true;
	maybeRenderFrame(true);
	forceUpdateCursor();
}
} // namespace

uint8_t grvPointerCursor(int x, int y)
{
	if (!grvRuntime)
		return CURSOR_DEFAULT;
	return static_cast<uint8_t>(
		grvRuntime->cursorStyleAt(x, y, state.ui.width, state.ui.height) & 0xff);
}

bool grvPointerClick(int x, int y)
{
	if (state.raycast.enabled || basementCapturePlaying)
		return true;
	if (grvPaletteFadeActive)
		return true;
	consoleLogf("INPUT", "left click client=({}, {}) GRV-active={}", x, y,
		grvRuntime.has_value());
	if (!grvRuntime)
		return false;
	const auto target = grvRuntime->activateAt(x, y, state.ui.width, state.ui.height);
	if (!target)
		return false;

	// The original new-game target begins the full title/opening sequence.
	// Keep the existing native player for that sequence while taking the target
	// itself (and all geometry/cursor metadata) directly from SCRIPT.GRV.
	if (state.mainMenu.active && *target == 0x03E8)
	{
		startNewGame();
		return true;
	}
	auto transition = grvRuntime->follow(*target);
	if (!transition)
	{
		std::println(stderr, "WARNING: GRV target 0x{:04X}: {}", *target, transition.error());
		return true;
	}
	const bool menuResume = grvGameMenuOpen && *target == kGrvGameMenuResume;
	const bool menuLoadedGame = grvGameMenuOpen && grvRuntime->inChildScript();
	if (menuResume || menuLoadedGame)
	{
		grvGameMenuOpen = false;
		setGameplayMusicMix(true);
	}
	const bool resumeChase = raycasterMenuOpen && menuResume;
	if (restoreMazeAfterMenu(*transition, resumeChase) && resumeChase)
	{
		resumeParkedRaycaster();
		return true;
	}
	applyGrvTransition(*transition);
	return true;
}

bool grvEscapeAction()
{
	if (basementCapturePlaying) return true;
	if (grvPaletteFadeActive)
		return true;

	// Input can arrive before the outer loop synchronizes a script transition.
	syncSceneMusicMix();
	if (grvGameMenuOpen)
	{
		const bool closeMenu = grvRuntime &&
			grvRuntime->activeLoop() == kGrvGameMenuLoop;
		const uint16_t target = closeMenu
			? kGrvGameMenuResume : kGrvGameMenuEntry;
		consoleLog("INPUT", closeMenu
			? "Escape closing GRV game menu"
			: "Escape returning to GRV game menu");
		auto transition = grvRuntime->follow(target);
		if (!transition)
		{
			std::println(stderr, "WARNING: GRV Escape target 0x{:04X}: {}",
				target, transition.error());
			return true;
		}
		if (closeMenu)
		{
			grvGameMenuOpen = false;
			if (raycasterMenuOpen && restoreMazeAfterMenu(*transition, true))
			{
				resumeParkedRaycaster();
				return true;
			}
			setGameplayMusicMix(true);
		}
		applyGrvTransition(*transition);
		return true;
	}
	if (state.raycast.enabled)
	{
		if (!grvRuntime)
		{
			consoleLog("INPUT",
				"Escape ignored in standalone raycaster: no parked GRV game menu");
			return true;
		}
		const auto target = grvRuntime->topBarTarget();
		if (!target)
		{
			consoleLog("INPUT", "Escape could not find the parked GRV menu action");
			return true;
		}
		consoleLog("INPUT", "Escape parking raycaster and opening GRV game menu");
		resetRaycastInput();
		state.raycast.enabled = false;
		raycasterMenuOpen = true;
		grvGameMenuOpen = true;
		setGameplayMusicMix(false);
#ifdef _WIN32
		ShowCursor(TRUE);
#endif
		refreshRendererForCurrentMode();
		const auto transition = grvRuntime->follow(*target);
		// DIAGNOSTIC (ESC blank screen): capture why nothing presents after
		// parking the raycaster. If currentVDX is null/empty here, the parked
		// menu transition produced no presentable frame and the 2D renderer
		// early-outs -> blank screen with live input.
		consoleLogf("INPUT",
			"ESC park diag: transition={} currentVDX={} frames={}",
			transition ? "ok" : "null",
			state.currentVDX ? "set" : "null",
			state.currentVDX ? state.currentVDX->frameData.size() : 0);
		if (!transition)
		{
			grvGameMenuOpen = false;
			raycasterMenuOpen = false;
			state.raycast.enabled = true;
			setGameplayMusicMix(true);
#ifdef _WIN32
			ShowCursor(FALSE);
#endif
			refreshRendererForCurrentMode();
			std::println(stderr, "WARNING: GRV raycaster menu target 0x{:04X}: {}",
				*target, transition.error());
			return true;
		}
		applyGrvTransition(*transition);
		return true;
	}
	if (!grvRuntime)
		return false;
	if (state.mainMenu.active && !grvRuntime->inChildScript())
	{
		// The title screen already owns its New/Load/Quit choices. Routing Escape
		// through the persistent in-game top hotspot can jump into a stale menu
		// branch and reset the live variable table, making valid saves appear gone.
		consoleLog("INPUT",
			"Escape ignored on main menu; save data and GRV state left unchanged");
		return true;
	}
	consoleLog("INPUT", "Escape requested GRV top-bar action");
	const auto target = grvRuntime->topBarTarget();
	if (!target)
		return false;
	grvGameMenuOpen = true;
	setGameplayMusicMix(false);
	const auto transition = grvRuntime->follow(*target);
	if (!transition)
	{
		grvGameMenuOpen = false;
		setGameplayMusicMix(true);
		std::println(stderr, "WARNING: GRV top-bar target 0x{:04X}: {}",
			*target, transition.error());
		return true;
	}
	applyGrvTransition(*transition);
	return true;
}

/*
===============================================================================
Function Name: grvKeyInput

Description:
		- Feeds character input to the active GRV input loop.
		- This includes the boot-menu cheat and in-game save-name editor.
===============================================================================
*/
void grvConsoleSolve()
{
	if (!grvRuntime || state.raycast.enabled || basementCapturePlaying || grvGameMenuOpen)
	{
		consoleLog("CONSOLE", "No active puzzle to solve");
		return;
	}
	if (grvTransitionDepth)
	{
		consoleLog("CONSOLE", "Wait for the current sequence to finish, then type SOLVE");
		return;
	}
	const auto transition = grvRuntime->solvePuzzle();
	if (!transition)
	{
		consoleLogf("CONSOLE", "solve: {}", transition.error());
		return;
	}
	applyGrvTransition(*transition);
}

void grvKeyInput(char c)
{
	if (state.raycast.enabled || basementCapturePlaying)
		return;
	if (grvPaletteFadeActive)
		return;
	if (grvRuntime)
	{
		const auto transition = grvRuntime->handleKey(static_cast<uint8_t>(c));
		if (!transition)
			std::println(stderr, "WARNING: GRV key handler: {}", transition.error());
		else if (*transition)
			applyGrvTransition(**transition);
		return;
	}

	// Compatibility fallback if SCRIPT.GRV was unavailable at boot.
	if (!state.mainMenu.active)
		return;
	static constexpr std::string_view cheat = "zaphodbeeblebrox";
	auto &buf = state.mainMenu.cheatBuffer;
	buf.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
	if (buf.size() > cheat.size())
		buf.erase(0, buf.size() - cheat.size());
	if (buf == cheat)
		enterFoyer();
}

// SCRIPT.GRV also runs the foyer and cheat room selector itself. Entering
// gameplay does not require LOADSCRIPT: those paths install the native
// game-menu top hotspot (17AB) while still in the top-level script.
static void syncSceneMusicMix()
{
	const bool scriptInGameplay = grvRuntime &&
		(grvRuntime->inChildScript() ||
			grvRuntime->topBarTarget() == kGrvGameMenuEntry);
	if (scriptInGameplay)
		state.mainMenu.active = false;
	setGameplayMusicMix(!grvGameMenuOpen && !state.mainMenu.active);
}

/*
===============================================================================
Function Name: init

Description:
		- Initializes the game environment.
		- Sets up the window, loads views, and plays intro videos.
		- Starts the main game loop.
		- Cleans up resources on exit.
===============================================================================
*/
void init()
{
    struct PrefetchScope
    {
        ~PrefetchScope() { shutdownVDXPrefetch(); }
    } prefetchScope;
	consoleLog("ENGINE", "engine initialization begin");
#ifdef _WIN32
	timeBeginPeriod(1);
	SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_ABOVE_NORMAL);
	SetPriorityClass(GetCurrentProcess(), ABOVE_NORMAL_PRIORITY_CLASS);
#endif
	initWindow();
	consoleLog("ENGINE", "window and renderer initialized");
	musicInit();
	setGameplayMusicMix(state.raycast.enabled);
	consoleLog("ENGINE", "music subsystem initialized");

	// Boot into the main menu: gu61 starts immediately, then sphinx.vdx from
	// INTRO.GJD plays once (synchronized with the music) and holds its last
	// frame as the menu backdrop. The two logo cutscenes only play on
	// "New Game" (see startNewGame). Skip the menu entirely in raycast mode.
	if (!state.raycast.enabled && !g_quitRequested)
	{
		if (!initializeGrvMainMenu())
		{
			xmiPlay("gu61");
			state.mainMenu.active = true;
			state.current_view = "INTRO:sphinx";
		}
	}

	if (!g_quitRequested)
	{
		viewHandler();
		maybeRenderFrame(true);

		if (!initCursors("ROB.GJD", scaleFactor))
		{
			std::println(stderr, "WARNING: Failed to initialize cursors, using system defaults");
		}
		else
		{
			// Ensure the correctly scaled cursor is shown immediately at startup
			forceUpdateCursor();
		}

		state.previous_room = state.current_room;
		state.ui.enabled = true;
	#ifdef _WIN32
		completeUpdateStartup();
	#endif

		bool running = true;
		while (running)
		{
			running = processEvents();
			if (!running)
				break; // Window is gone — do not render after WM_QUIT
			syncSceneMusicMix();
			viewHandler();
            maybeRenderFrame(false, true);
		}
	}

	save_config("config.json");

	//
	// Cleanup
	//

	// Music
	musicShutdown();

	// PCM
	audioShutdown();

    // Resources
    shutdownVDXPrefetch();
	if (state.currentVDX)
	{
		unloadVDX(state.currentVDX->filename);
	}
	state.transientVDX.reset();
	cleanupCursors();
	cleanupWindow();
	consoleLog("ENGINE", "engine shutdown complete");
#ifdef _WIN32
	timeEndPeriod(1);
	SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_NORMAL);
	SetPriorityClass(GetCurrentProcess(), NORMAL_PRIORITY_CLASS);
#endif
}
