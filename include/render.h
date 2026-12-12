#ifndef RENDER_H
#define RENDER_H

#include <vector>
#include <cstdint>
#include <span>
#include <array>
#include "bitmap.h"

inline size_t videoPaletteOffset(size_t width, size_t height, size_t stride = 3)
{
    return (width * height * stride + 3) & ~size_t{3};
}

inline std::array<uint32_t, 256> packVideoPalette(const std::array<RGBColor, 256> &palette)
{
    std::array<uint32_t, 256> words{};
    for (size_t i = 0; i < words.size(); ++i)
        words[i] = uint32_t(palette[i].r) | (uint32_t(palette[i].g) << 8) |
            (uint32_t(palette[i].b) << 16) | 0xff000000u;
    return words;
}

struct VDXFile;
struct VideoUploadState
{
    const VDXFile *source = nullptr;
    uint64_t identity = 0;
    uint64_t version = 0;
    size_t frame = 0;
    size_t firstRow = 0;
    bool valid = false;
};
std::span<const size_t> updateIndexedRows(std::span<const uint8_t> pixels,
    std::vector<uint8_t> &previous, int width, int height, bool forceFull,
    const VDXFile *source, size_t frame, size_t firstRow, VideoUploadState &state);

//================================================================================

// Function prototypes
void convertRGBtoBGRA_SSE(const uint8_t *rgbData, uint8_t *bgraData, size_t pixelCount);
void convertRGBRowToBGRA(const uint8_t *rgbRow, uint8_t *bgraRow, size_t width);
void resizeFrameBuffers(std::vector<uint8_t> &previousFrameData, bool &forceFullUpdate, uint32_t width, uint32_t height);
std::span<const size_t> getChangedRowsAndUpdatePrevious(std::span<const uint8_t> rgbData, std::vector<uint8_t> &previousFrameData, int width, int height, bool forceFull, size_t pixelStride = 3);

#endif // RENDER_H
