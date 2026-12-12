#ifndef V64TNG_CONSOLE_H
#define V64TNG_CONSOLE_H

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

// Renderer-independent in-game console.  The console is an owned, per-pixel
// alpha Win32 overlay, so the exact same implementation sits above both the
// Direct3D and Vulkan swap chains without either renderer owning text state.
void initializeGameConsole(HWND owner);
void shutdownGameConsole();
void syncGameConsoleOverlay();
void toggleGameConsole();
void openGameConsole();
bool gameConsoleActive();

bool gameConsoleKeyDown(WPARAM key);
bool gameConsoleChar(wchar_t character);
bool gameConsoleMouseWheel(short delta);

#include "console_log.h"

#endif // V64TNG_CONSOLE_H
