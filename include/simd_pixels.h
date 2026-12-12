#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include "bitmap.h"

// Same level ordering as GameState::SIMDLevel. Set during startup, before workers.
void setPixelSimdLevel(unsigned level);
void expandVdxTile(uint16_t map, uint8_t one, uint8_t zero, uint8_t *indices);
void materializeIndexedRgb(std::span<const uint8_t> indices,
    std::span<const RGBColor> palette, std::span<uint8_t> rgb);
void convertIndexedRowToBGRA(const uint8_t *indices, const uint32_t *palette,
    uint8_t *destination, size_t pixels);
void swizzleBGRAtoRGBA(uint8_t *pixels, size_t count);
// At most eight input frames per call; interleaved signed-16 stereo output.
void interpolatePcmBatch(const float *left0, const float *right0,
    const float *left1, const float *right1, const float *fraction,
    float volume, int16_t *output, size_t frames);
