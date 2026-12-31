// basement.h

#ifndef BASEMENT_H
#define BASEMENT_H

#include <cstdint>
#include <array>

// Basement maze map dimensions
inline constexpr int MAP_ROWS = 109;
inline constexpr int MAP_COLS = 59;

// Tile map type: fixed-size constexpr array (read-only map data, lives in .rodata)
using TileMap = std::array<std::array<uint8_t, MAP_COLS>, MAP_ROWS>;

// The far end of the winding passage shares a wall with the entrance.
// Only its east face opens into the crypt. The three wall IDs encode the
// horizontal position across the arch for the CPU, Vulkan and D3D renderers.
inline constexpr int cryptWallX = 31;
inline constexpr int cryptWallY = 105;
inline constexpr uint8_t cryptArchFirst = 2;
inline constexpr bool atCryptExit(float x, float y)
{
    return x >= cryptWallX + 1 && x < cryptWallX + 2 &&
           y >= cryptWallY && y < cryptWallY + 3;
}

// Global basement maze map (immutable)
extern const TileMap basementMap;

#endif // BASEMENT_H
