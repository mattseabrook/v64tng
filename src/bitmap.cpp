// bitmap.cpp

#include "bitmap.h"
#include "simd_pixels.h"
#include <cstring>

bool readStillPalette(std::span<const uint8_t> data, std::span<RGBColor> palette,
                      std::span<const uint8_t> preservedEntries)
{
    if (data.size() < 6 || palette.size() < 256)
        return false;
    const auto depth = readLittleEndian16(data.subspan(4));
    if (depth > 8 || (!preservedEntries.empty() && preservedEntries.size() < 256))
        return false;
    const size_t count = size_t{1} << depth;
    if (data.size() < 6 + count * 3)
        return false;
    for (size_t i = 0; i < count; ++i)
        if (preservedEntries.empty() || !preservedEntries[i])
            palette[i] = {data[6 + i * 3], data[7 + i * 3], data[8 + i * 3]};
    return true;
}

bool getBitmapDataChecked(
    std::span<const uint8_t> chunkData,
    std::span<RGBColor> palette,
    std::span<uint8_t> outputFrame,
    std::span<uint8_t> outputIndices,
    std::span<const uint8_t> preservedPaletteEntries)
{
    if (chunkData.size() < 6)
        return false;
    const auto numXTiles = readLittleEndian16(chunkData);
    const auto numYTiles = readLittleEndian16(chunkData.subspan(2));
    const auto colourDepth = readLittleEndian16(chunkData.subspan(4));
    const size_t width = numXTiles * 4u;
    const size_t tiles = size_t(numXTiles) * numYTiles;
    const size_t pixels = tiles * 16;
    if (((!outputFrame.empty() || outputIndices.empty()) && outputFrame.size() != pixels * 3) ||
        (!outputIndices.empty() && outputIndices.size() != pixels) ||
        !readStillPalette(chunkData, palette, preservedPaletteEntries))
        return false;
    const auto imageData = chunkData.subspan(6 + (size_t{1} << colourDepth) * 3);
    if (tiles > imageData.size() / 4)
        return false;
    auto decode = [&]<bool writeRgb, bool writeIndices>() {
        size_t imgOffset = 0;
        for (size_t tileY = 0; tileY < numYTiles; ++tileY)
            for (size_t tileX = 0; tileX < numXTiles; ++tileX)
            {
                const uint8_t colour1 = imageData[imgOffset++];
                const uint8_t colour0 = imageData[imgOffset++];
                const uint16_t map = readLittleEndian16(imageData.subspan(imgOffset, 2));
                imgOffset += 2;
                alignas(16) uint8_t tile[16];
                expandVdxTile(map, colour1, colour0, tile);
                size_t row = tileY * 4 * width + tileX * 4;
                for (size_t r = 0; r < 4; ++r, row += width)
                {
                    if constexpr (writeIndices)
                        std::memcpy(outputIndices.data() + row, tile + r * 4, 4);
                    if constexpr (writeRgb)
                        for (size_t c = 0; c < 4; ++c)
                        {
                            const auto color = palette[tile[r * 4 + c]];
                            const size_t rgb = (row + c) * 3;
                            outputFrame[rgb] = color.r;
                            outputFrame[rgb + 1] = color.g;
                            outputFrame[rgb + 2] = color.b;
                        }
                }
            }
    };
    if (outputFrame.empty())
        decode.template operator()<false, true>();
    else if (outputIndices.empty())
        decode.template operator()<true, false>();
    else
        decode.template operator()<true, true>();
    return true;
}

void materializeIndexedFrame(
    std::span<const uint8_t> indices,
    std::span<const RGBColor> palette,
    std::span<uint8_t> frame)
{
    materializeIndexedRgb(indices, palette, frame);
}
