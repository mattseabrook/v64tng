// vdx.h

#ifndef VDX_H
#define VDX_H

#include <cstdint>
#include <vector>
#include <array>
#include <string>
#include <span>
#include <expected>
#include <functional>
#include <memory>
#include <atomic>

inline uint64_t nextVDXSurfaceIdentity()
{
    static std::atomic<uint64_t> next{1};
    return next.fetch_add(1, std::memory_order_relaxed);
}

#include "bitmap.h"

/*
===============================================================================

    7th Guest - VDX Parser

    This header file contains the structs and function prototypes for parsing
    VDX headers and chunks.

===============================================================================
*/

//
// VDXChunk struct
//
struct VDXChunk
{
    uint8_t chunkType;
    uint8_t coding;
    uint32_t dataSize;
    uint8_t lengthMask;
    uint8_t lengthBits;
    std::span<const uint8_t> data;
};

//
// VDXFile struct
//
struct VDXStreamContext;
struct VDXFile
{
    uint64_t surfaceIdentity = nextVDXSurfaceIdentity();
    std::string filename;
    uint16_t identifier;
    std::array<uint8_t, 4> unknown;
    uint16_t frameRate = 0;
    uint8_t rateOverride = 0;
    uint16_t playbackFlags = 0;
    int width = 0;
    int height = 0;
    // Owning local storage for copied input bytes (standalone file path).
    std::vector<uint8_t> rawData;
    // Non-owning view over source bytes (points to rawData or mapped archive memory).
    std::span<const uint8_t> rawView;
    // Keeps mapped archive memory alive when rawView points outside rawData.
    std::shared_ptr<const uint8_t> externalDataOwner;
    std::vector<VDXChunk> chunks;
    // Logical frame slots, shared by duplicate chunks. Indexed runtime frames
    // keep empty RGB placeholders; consumers use vdxFramePixels for RGB access.
    std::vector<std::shared_ptr<std::vector<uint8_t>>> frameData;
    // Native VDX decoding remains palette-indexed.  Preserve that parallel
    // representation so GRV opcode 49h can identify exactly which palette
    // entries the current background uses before decoding the next still.
    std::vector<std::shared_ptr<std::vector<uint8_t>>> frameIndices;
    // Legacy eager palettes for tool callers; runtime clips use palette IDs.
    // This is required for FIRSTFRAME_NEXT_VIDEO: decoding may continue for
    // caching, but the persistent room plate is frame zero with its palette.
    std::vector<std::array<RGBColor, 256>> framePalettes;
    // Runtime clips retain indices and palette IDs. Tools can keep the legacy
    // eager RGB representation by leaving preferIndexed false.
    bool preferIndexed = false;
    std::vector<uint32_t> framePaletteIds;
    std::vector<std::array<RGBColor, 256>> paletteTable;
    mutable std::vector<uint8_t> materializedFrame;
    bool streamOnPlay = false;
    std::shared_ptr<const VDXStreamContext> streamContext;
    std::vector<std::vector<size_t>> frameDirtyRows;
    static constexpr size_t dirtyHistoryDepth = 8;
    std::array<std::vector<size_t>, dirtyHistoryDepth> dirtyRowHistory;
    std::array<uint64_t, dirtyHistoryDepth> dirtyHistoryVersions{};
    uint64_t contentVersion = 0;
    bool streamingUpdates = false;
    std::shared_ptr<const std::atomic<bool>> decodeCancellation;
    std::array<RGBColor, 256> palette{};
    bool paletteMergeConsumed = false;
    std::vector<uint8_t> audioData;
    bool parsed = false;
};

struct VDXDecodeContext
{
    std::span<const uint8_t> background;
    std::span<const uint8_t> backgroundIndices;
    std::span<const uint8_t> foregroundIndices;
    std::span<const RGBColor> palette;
    bool mergePaletteOnce = false;
};

// Immutable ownership for worker decode inputs. RGB is needed only when an
// indexed background is unavailable; normal gameplay snapshots remain indexed.
struct VDXStreamContext
{
    std::vector<uint8_t> background;
    std::vector<uint8_t> backgroundIndices;
    std::vector<uint8_t> foregroundIndices;
    std::array<RGBColor, 256> palette{};
    bool mergePaletteOnce = false;
};
std::shared_ptr<const VDXStreamContext> captureVDXDecodeContext(const VDXDecodeContext &context);

[[nodiscard]] constexpr bool vdxChunkIsCompressed(const VDXChunk &chunk)
{
    return chunk.coding == 0x77;
}

[[nodiscard]] constexpr bool vdxSkipStill(uint16_t grvVideoFlags)
{
    return (grvVideoFlags & (1u << 5)) != 0;
}

VDXFile parseVDXFile(std::string_view filename, std::span<const uint8_t> buffer);
VDXFile parseVDXFile(std::string_view filename, std::vector<uint8_t> &&buffer);
VDXFile parseVDXFileBorrowed(std::string_view filename, std::span<const uint8_t> buffer, std::shared_ptr<const uint8_t> owner);
void parseVDXChunks(VDXFile &vdxFile);
std::span<const uint8_t> vdxFramePixels(const VDXFile &vdxFile, size_t frame);
const std::array<RGBColor, 256> &vdxFramePalette(const VDXFile &vdxFile, size_t frame);
void parseVDXChunks(
    VDXFile &vdxFile,
    std::span<const uint8_t> background,
    uint16_t grvVideoFlags);
void parseVDXChunks(
    VDXFile &vdxFile,
    const VDXDecodeContext &context,
    uint16_t grvVideoFlags);
[[nodiscard]] double vdxPlaybackRate(
    const VDXFile &vdxFile,
    size_t playbackFrameCount = 0);
void vdxPlay(
    const std::string &filename,
    VDXFile *preloadedVdx = nullptr,
    bool startPreparedMusicAtFrameZero = false);
// Console previews must play exactly once.  A separate entry point also avoids
// consuming the Space used between the PLAY verb and its argument as a skip.
void vdxPlayUnskippable(const std::string &filename, VDXFile *preloadedVdx);
// Repeats a preloaded silent animation until the supplied initialization gate
// opens. Used for the original MIDI-driver preparation screen.
void vdxPlayUntil(
    const std::string &filename,
    VDXFile *preloadedVdx,
    const std::function<bool()> &complete);
std::expected<VDXFile, std::string> loadSingleVDX(const std::string &room, const std::string &vdxName);
VDXFile &getOrLoadVDX(const std::string &name);
void unloadVDX(const std::string &name);
void prefetchVDX(const std::string &room, const std::string &name);
std::unique_ptr<VDXFile> takePrefetchedVDX(const std::string &room, const std::string &name);
void shutdownVDXPrefetch();

#endif // VDX_H
