// cursor.h

#ifndef CURSOR_H
#define CURSOR_H

#include <cstdint>
#include <array>
#include <vector>
#include <string_view>
#include <span>
#include <stdexcept>
#include <unordered_set>
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include "cursor_decode.h"

//
// LoadedCursor structure
//
struct LoadedCursor
{
    CursorImage image;
    std::vector<HCURSOR> winHandles;
    std::vector<std::vector<uint8_t>> rgbaFrames;
    uint8_t currentFrame = 0;
};

// Cursor system globals
extern std::array<LoadedCursor, 11> g_cursors;
extern CursorType g_activeCursorType;
extern uint64_t g_cursorLastFrameTime;
extern bool g_cursorsInitialized;
inline constexpr double CURSOR_FPS = 15.0;

//=============================================================================

// Function prototypes
std::vector<uint8_t> scaleRGBA(const std::vector<uint8_t> &src, int srcW, int srcH, int dstW, int dstH);
bool initCursors(const std::string_view &robPath, float scale);
void recreateScaledCursors(float scale);
void updateCursorAnimation();
HCURSOR getCurrentCursor();
HCURSOR getTransparentCursor();
HCURSOR createWindowsCursor(const std::vector<uint8_t> &rgbaData, int width, int height);
void cleanupCursors();

#endif // CURSOR_H
