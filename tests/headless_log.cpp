#include "console_log.h"

// Keep engine decoder/VM tests independent of the Win32 console overlay.
bool consoleWants(std::string_view) { return false; }
void consoleLog(std::string_view, std::string_view) {}
