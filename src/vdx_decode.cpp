// VDX indexing and decoding are independent of playback and mutable game state.
#include "vdx.h"
#include "lzss.h"
#include "delta.h"
#include "console_log.h"

#include <algorithm>
#include <cstring>
#include <stdexcept>

namespace
{
constexpr uint32_t readLE32(const uint8_t *p)
{
	return static_cast<uint32_t>(p[0]) |
		   (static_cast<uint32_t>(p[1]) << 8) |
		   (static_cast<uint32_t>(p[2]) << 16) |
		   (static_cast<uint32_t>(p[3]) << 24);
}

void parseVDXChunksFromSpan(VDXFile &vdxFile, std::span<const uint8_t> rawSpan)
{
	if (rawSpan.size() < 8)
	{
		// Graceful failure for malformed/truncated files.
		vdxFile.identifier = 0;
		vdxFile.unknown.fill(0);
		vdxFile.frameRate = 0;
		return;
	}

	// Pre-reserve an accurate chunk count to avoid vector growth
	size_t preCount = 0;
	size_t off = 8;
	while (off + 8 <= rawSpan.size())
	{
		const uint32_t dataSize = readLE32(rawSpan.data() + off + 2);
		const size_t next = off + 8u + static_cast<size_t>(dataSize);
		if (next > rawSpan.size())
		{
			// Trailing/partial chunk; stop parsing rather than aborting startup.
			break;
		}
		++preCount;
		off = next;
	}
	vdxFile.chunks.reserve(preCount);

	vdxFile.identifier = static_cast<uint16_t>(rawSpan[0] | (rawSpan[1] << 8));
	std::copy(rawSpan.begin() + 2, rawSpan.begin() + 6, vdxFile.unknown.begin());
	vdxFile.frameRate = static_cast<uint16_t>(rawSpan[6] | rawSpan[7] << 8);
	consoleLogf("VDX", "index {} bytes={} id=0x{:04X} header-rate={} chunks={}",
		vdxFile.filename, rawSpan.size(), vdxFile.identifier, vdxFile.frameRate, preCount);

	size_t offset = 8;
	while (offset + 8 <= rawSpan.size())
	{
		VDXChunk chunk;
		chunk.chunkType = rawSpan[offset];
		chunk.coding = rawSpan[offset + 1];
		chunk.dataSize = readLE32(rawSpan.data() + offset + 2);
		chunk.lengthMask = rawSpan[offset + 6];
		chunk.lengthBits = rawSpan[offset + 7];
		offset += 8;

		if (offset + static_cast<size_t>(chunk.dataSize) > rawSpan.size())
		{
			// Truncated tail; keep already parsed chunks.
			break;
		}
		chunk.data = rawSpan.subspan(offset, chunk.dataSize);
		offset += chunk.dataSize;
		vdxFile.chunks.push_back(std::move(chunk));
	}
}

void initializeVDXFilename(VDXFile &vdxFile, std::string_view filename)
{
	const auto lastDot = filename.find_last_of('.');
	vdxFile.filename = (lastDot == std::string_view::npos) ? std::string(filename) : std::string(filename.substr(0, lastDot));
}

} // namespace

/*
===============================================================================
Function Name: parseVDXFile

Description:
	- Parses the VDX data and returns a VDXFile object containing the parsed data.

Parameters:
	- filename: The filename for the VDX data.
	- buffer: A vector containing the VDX data to be parsed.

Return:
	- A VDXFile object containing the parsed VDX data.

Notes:
	- None.
===============================================================================
*/
VDXFile parseVDXFile(std::string_view filename, std::span<const uint8_t> buffer)
{
	VDXFile vdxFile;
	initializeVDXFilename(vdxFile, filename);
	vdxFile.rawData.assign(buffer.begin(), buffer.end());
	vdxFile.rawView = std::span<const uint8_t>{vdxFile.rawData};
	parseVDXChunksFromSpan(vdxFile, vdxFile.rawView);
	return vdxFile;
}

/*
===============================================================================
Function Name: parseVDXFile (move overload)

Description:
	- Same as parseVDXFile but takes ownership of the buffer via move,
	  avoiding a full copy of the raw data.
===============================================================================
*/
VDXFile parseVDXFile(std::string_view filename, std::vector<uint8_t> &&buffer)
{
	VDXFile vdxFile;
	initializeVDXFilename(vdxFile, filename);
	vdxFile.rawData = std::move(buffer); // Zero-copy move from owned caller buffer
	vdxFile.rawView = std::span<const uint8_t>{vdxFile.rawData};
	parseVDXChunksFromSpan(vdxFile, vdxFile.rawView);
	return vdxFile;
}

VDXFile parseVDXFileBorrowed(std::string_view filename, std::span<const uint8_t> buffer, std::shared_ptr<const uint8_t> owner)
{
	VDXFile vdxFile;
	initializeVDXFilename(vdxFile, filename);
	vdxFile.externalDataOwner = std::move(owner);
	vdxFile.rawView = buffer;
	parseVDXChunksFromSpan(vdxFile, vdxFile.rawView);
	return vdxFile;
}

/*
===============================================================================
Function Name: parseVDXChunks

Description:
	- Parses the VDX chunks and decompresses the data where necessary.

Parameters:
	- vdxFile: Fully populated VDXFile object.
===============================================================================
*/
void parseVDXChunks(
	VDXFile &vdxFile,
	std::span<const uint8_t> background,
	uint16_t grvVideoFlags)
{
	parseVDXChunks(vdxFile, VDXDecodeContext{
		.background = background,
		.backgroundIndices = {},
		.foregroundIndices = {},
		.palette = {},
		.mergePaletteOnce = false}, grvVideoFlags);
}

void parseVDXChunks(
	VDXFile &vdxFile,
	const VDXDecodeContext &context,
	uint16_t grvVideoFlags)
{
	const bool foregroundStill = (grvVideoFlags & (1u << 1)) != 0;
	const bool transparentOverlay = (grvVideoFlags & (1u << 7)) != 0;
	const bool skipStill = vdxSkipStill(grvVideoFlags) || transparentOverlay;
	std::array<RGBColor, 256> palette{};
	if (context.palette.size() >= palette.size())
		std::ranges::copy_n(context.palette.begin(), palette.size(), palette.begin());
	// The VDX palette buffer and the palette currently driving the indexed
	// display are distinct native states. Flag-5 stills load the former without
	// applying it; flag-7 deltas may update it while retaining the latter.
	auto workingPalette = palette;
	std::array<uint8_t, 256> preservedEntries{};
	if (context.mergePaletteOnce)
	{
		for (const uint8_t index : context.backgroundIndices)
			preservedEntries[index] = 1;
	}
	bool mergePending = context.mergePaletteOnce;

	// Pre-count frame-producing chunks to reserve frameData (less reallocs)
	size_t frameCount = 0;
	size_t storedAudioBytes = 0;
	for (const auto &chunk : vdxFile.chunks)
	{
		if (chunk.chunkType == 0x80) storedAudioBytes += chunk.data.size();
		if (chunk.chunkType == 0x20 || chunk.chunkType == 0x25 || chunk.chunkType == 0x00)
		{
			++frameCount;
		}
	}
	// Stored compressed sizes are a reservation hint, not an upper bound.
	vdxFile.audioData.reserve(storedAudioBytes);
	vdxFile.frameData.reserve(frameCount);
	vdxFile.frameIndices.reserve(frameCount);
    if (vdxFile.preferIndexed)
    {
        vdxFile.framePaletteIds.reserve(frameCount);
        vdxFile.frameDirtyRows.reserve(frameCount);
    }
    else vdxFile.framePalettes.reserve(frameCount);

	vdxFile.playbackFlags = grvVideoFlags;
	// Process chunks
	for (auto &chunk : vdxFile.chunks)
	{
        if (vdxFile.decodeCancellation && vdxFile.decodeCancellation->load(std::memory_order_relaxed))
            throw std::runtime_error("VDX decode cancelled");
		std::span<const uint8_t> dataToProcess;

		if (vdxChunkIsCompressed(chunk))
		{
			static thread_local std::vector<uint8_t> decompBuffer;
			auto decompressed = lzssDecompressInto(chunk.data, chunk.lengthMask, chunk.lengthBits, decompBuffer);
			if (!decompressed)
				throw std::runtime_error("Invalid compressed VDX chunk in " + vdxFile.filename + ": " + decompressed.error());
			dataToProcess = std::span<const uint8_t>{decompBuffer}.first(*decompressed);
		}
		else
		{
			// Zero-copy for non-compressed
			dataToProcess = chunk.data;
		}

		switch (chunk.chunkType)
		{
		case 0x20:
		case 0x25:
		{
			// Get prev frame span (empty for first)
			std::span<const uint8_t> prevFrame;
			std::span<const uint8_t> prevIndices;
			if (!vdxFile.frameData.empty())
			{
				prevFrame = std::span<const uint8_t>(*vdxFile.frameData.back());
				if (!vdxFile.frameIndices.empty())
					prevIndices = std::span<const uint8_t>(*vdxFile.frameIndices.back());
			}

			// Set dimensions from first static frame
			if (chunk.chunkType == 0x20 && vdxFile.width == 0)
			{
				if (dataToProcess.size() < 6)
					throw std::runtime_error("Truncated VDX bitmap header in " + vdxFile.filename);
				const uint16_t numXTiles = readLittleEndian16(dataToProcess.subspan(0, 2));
				const uint16_t numYTiles = readLittleEndian16(dataToProcess.subspan(2, 2));
				if (numXTiles == 0 || numYTiles == 0 || numXTiles > 4096 || numYTiles > 4096)
					throw std::runtime_error("Invalid VDX bitmap dimensions in " + vdxFile.filename);
				vdxFile.width = numXTiles * 4;
				vdxFile.height = numYTiles * 4;
			}

			// Preallocate new frame buffer with exact size
			const size_t frameSize = static_cast<size_t>(vdxFile.width) * vdxFile.height * 3;
            auto newFrame = std::make_shared<std::vector<uint8_t>>();
            auto ensureRgb = [&] { newFrame->resize(frameSize); };
			auto newIndices = std::make_shared<std::vector<uint8_t>>(frameSize / 3);
			bool haveIndices = false;
            std::vector<uint8_t> dirtyRows;
            if (vdxFile.preferIndexed)
                dirtyRows.assign(static_cast<size_t>(vdxFile.height), chunk.chunkType == 0x20 ? 1 : 0);

			if (chunk.chunkType == 0x20)
			{
				if (foregroundStill)
				{
					// VIDEO_TRANSITION_REF decodes the still into the persistent
					// foreground matte, not into the visible background. Source FF
					// leaves the previous matte untouched; opcode-high-bit form turns
					// every written source pixel into an FF protection mask.
					auto decodedIndices = std::vector<uint8_t>(newIndices->size());
					if (!getBitmapDataChecked(dataToProcess, workingPalette,
						{}, std::span{decodedIndices}))
						throw std::runtime_error("Invalid VDX foreground still in " + vdxFile.filename);
					if (context.foregroundIndices.size() == newIndices->size())
						std::memcpy(newIndices->data(), context.foregroundIndices.data(), newIndices->size());
					const bool makeProtectionMask =
						(grvVideoFlags & (1u << 2)) != 0;
					for (size_t pixel = 0; pixel < decodedIndices.size(); ++pixel)
					{
						if (decodedIndices[pixel] != 0xff)
							(*newIndices)[pixel] = makeProtectionMask
								? uint8_t{0xff} : decodedIndices[pixel];
					}
					haveIndices = true;
				}
				else if (skipStill)
				{
					// BF5 deliberately discards the VDX's still pixels.
					// Its palette is staged but is not applied until a delta carries
					// a local palette update. BF7 also discards this still.
					if (!readStillPalette(dataToProcess, workingPalette,
						mergePending
							? std::span<const uint8_t>{preservedEntries}
							: std::span<const uint8_t>{}))
						throw std::runtime_error("Invalid VDX bitmap palette in " + vdxFile.filename);
					if (context.backgroundIndices.size() == newIndices->size())
					{
						std::memcpy(newIndices->data(), context.backgroundIndices.data(), newIndices->size());
						haveIndices = true;
					}
                    else if (context.background.size() == frameSize)
                    {
                        ensureRgb();
                        std::memcpy(newFrame->data(), context.background.data(), frameSize);
                    }
				}
				else if (!getBitmapDataChecked(dataToProcess, workingPalette,
					{}, std::span{*newIndices},
					mergePending
						? std::span<const uint8_t>{preservedEntries}
						: std::span<const uint8_t>{}))
				{
					throw std::runtime_error("Invalid VDX bitmap payload in " + vdxFile.filename);
				}
				else
				{
					haveIndices = true;
					palette = workingPalette;
				}
				if (mergePending)
				{
					mergePending = false;
					vdxFile.paletteMergeConsumed = true;
				}
			}
			else
			{
				// Delta: Copy prev if exists using memcpy for 2-3x faster copy
                if (!prevFrame.empty() || !prevIndices.empty())
				{
                    if ((!prevFrame.empty() && prevFrame.size() != frameSize) ||
                        (!prevIndices.empty() && prevIndices.size() != newIndices->size()))
						throw std::runtime_error("VDX delta frame dimensions changed in " + vdxFile.filename);
					if (prevIndices.size() == newIndices->size())
					{
						std::memcpy(newIndices->data(), prevIndices.data(), newIndices->size());
						haveIndices = true;
					}
					else
                    {
                        ensureRgb();
                        std::memcpy(newFrame->data(), prevFrame.data(), frameSize);
                    }
				}
                else if (context.background.size() == frameSize ||
                    context.backgroundIndices.size() == newIndices->size())
				{
					if (context.backgroundIndices.size() == newIndices->size())
					{
						std::memcpy(newIndices->data(), context.backgroundIndices.data(), newIndices->size());
						haveIndices = true;
					}
                    else
                    {
                        ensureRgb();
                        std::memcpy(newFrame->data(), context.background.data(), frameSize);
                    }
				}
                if (!haveIndices) ensureRgb();
				std::span<uint8_t> mutableFrame{*newFrame};
				const bool appliesPalette = dataToProcess.size() >= 2 &&
					readLittleEndian16(dataToProcess) != 0 && !transparentOverlay;
				if (!getDeltaBitmapDataChecked(dataToProcess, workingPalette,
					haveIndices ? std::span<uint8_t>{} : mutableFrame,
					vdxFile.width,
					haveIndices ? std::span<uint8_t>{*newIndices} : std::span<uint8_t>{},
                    transparentOverlay ? context.foregroundIndices : std::span<const uint8_t>{}, {}, dirtyRows))
					throw std::runtime_error("Invalid VDX delta payload in " + vdxFile.filename);
				if (appliesPalette)
					palette = workingPalette;
			}
            if (haveIndices && !vdxFile.preferIndexed)
            {
                ensureRgb();
				materializeIndexedFrame(*newIndices, palette, *newFrame);
            }
            else if (!haveIndices)
				newIndices->clear();

			// Add frame: Move the new frame
			vdxFile.frameData.push_back(std::move(newFrame));
			vdxFile.frameIndices.push_back(std::move(newIndices));
            if (vdxFile.preferIndexed)
            {
                auto &rows = vdxFile.frameDirtyRows.emplace_back();
                for (size_t row = 0; row < dirtyRows.size(); ++row)
                    if (dirtyRows[row]) rows.push_back(row);
            }
            if (vdxFile.preferIndexed)
            {
                auto found = std::find(vdxFile.paletteTable.begin(), vdxFile.paletteTable.end(), palette);
                if (found == vdxFile.paletteTable.end())
                {
                    vdxFile.framePaletteIds.push_back(static_cast<uint32_t>(vdxFile.paletteTable.size()));
                    vdxFile.paletteTable.push_back(palette);
                }
                else
                    vdxFile.framePaletteIds.push_back(static_cast<uint32_t>(found - vdxFile.paletteTable.begin()));
            }
            else vdxFile.framePalettes.push_back(palette);
			break;
		}
		case 0x80:
			// Audio: Append directly (minimal copy)
			vdxFile.audioData.insert(vdxFile.audioData.end(), dataToProcess.begin(), dataToProcess.end());
			break;
		case 0x00:
			// Duplicate last frame: share the existing buffer via shared_ptr.
			if (!vdxFile.frameData.empty())
			{
				vdxFile.frameData.push_back(vdxFile.frameData.back());
				vdxFile.frameIndices.push_back(vdxFile.frameIndices.back());
                if (vdxFile.preferIndexed) vdxFile.frameDirtyRows.emplace_back();
                if (vdxFile.preferIndexed)
                    vdxFile.framePaletteIds.push_back(vdxFile.framePaletteIds.back());
                else vdxFile.framePalettes.push_back(vdxFile.framePalettes.back());
			}
			break;
		}
	}
	vdxFile.palette = palette;
	vdxFile.parsed = true;
	consoleLogf("VDX", "decoded {} frames={} audio-bytes={} dimensions={}x{} flags=0x{:04X}",
		vdxFile.filename, vdxFile.frameData.size(), vdxFile.audioData.size(),
		vdxFile.width, vdxFile.height, grvVideoFlags);

	// Clear chunks after processing (free memory)
	vdxFile.chunks.clear();
	// Source bytes are no longer needed after decode; release as early as possible.
	vdxFile.rawData.clear();
	vdxFile.rawView = {};
	vdxFile.externalDataOwner.reset();
}

void parseVDXChunks(VDXFile &vdxFile)
{
	parseVDXChunks(vdxFile, std::span<const uint8_t>{}, 0);
}

const std::array<RGBColor, 256> &vdxFramePalette(const VDXFile &file, size_t frame)
{
    if (frame < file.framePaletteIds.size() && file.framePaletteIds[frame] < file.paletteTable.size())
        return file.paletteTable[file.framePaletteIds[frame]];
    if (frame < file.framePalettes.size()) return file.framePalettes[frame];
    return file.palette;
}

std::span<const uint8_t> vdxFramePixels(const VDXFile &file, size_t frame)
{
    if (frame < file.frameData.size() && file.frameData[frame] && !file.frameData[frame]->empty())
        return *file.frameData[frame];
    if (frame >= file.frameIndices.size() || !file.frameIndices[frame] || file.frameIndices[frame]->empty())
        return {};
    const auto &indices = *file.frameIndices[frame];
    file.materializedFrame.resize(indices.size() * 3);
    materializeIndexedFrame(indices, vdxFramePalette(file, frame), file.materializedFrame);
    return file.materializedFrame;
}

std::shared_ptr<const VDXStreamContext> captureVDXDecodeContext(const VDXDecodeContext &context)
{
    auto owned = std::make_shared<VDXStreamContext>();
    owned->backgroundIndices.assign(context.backgroundIndices.begin(), context.backgroundIndices.end());
    owned->foregroundIndices.assign(context.foregroundIndices.begin(), context.foregroundIndices.end());
    if (context.backgroundIndices.empty() || context.backgroundIndices.size() * 3 != context.background.size())
        owned->background.assign(context.background.begin(), context.background.end());
    if (context.palette.size() >= owned->palette.size())
        std::copy_n(context.palette.begin(), owned->palette.size(), owned->palette.begin());
    owned->mergePaletteOnce = context.mergePaletteOnce;
    return owned;
}
