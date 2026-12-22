#include "console.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cctype>
#include <array>
#include <cstdint>
#include <filesystem>
#include <format>
#include <mutex>
#include <ranges>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>
#include <memory>
#include "config.h"
#include <emmintrin.h>

#include "assets.h"
#include "game.h"
#include "rl.h"
#include "vdx.h"

namespace
{
constexpr wchar_t kOverlayClass[] = L"v64tngConsoleOverlay";
constexpr UINT_PTR kRefreshTimer = 0xC065;
constexpr UINT kRefreshMilliseconds = 33;
constexpr UINT_PTR kBlinkTimer = 0xC064;
constexpr UINT kBlinkMilliseconds = 500;
constexpr size_t kMaximumLogLines = 4096;
constexpr size_t kLogBlockLines = 64;
constexpr size_t kLogLineBytes = 512;
struct LogEntry
{
    std::array<char, kLogLineBytes> text{};
    uint16_t length = 0;
};
std::atomic<unsigned> traceMask{0}; // GRV=1, VDX=2
std::atomic<bool> loggingEnabled{true};

struct ConsoleState
{
	HWND owner = nullptr;
	HWND overlay = nullptr;
	HFONT font = nullptr;
	std::mutex linesMutex;
	// Bounded POD storage. The mutex serializes multiple producers and snapshots;
	// publishing a head index alone would not make slot reuse race-free.
	std::array<std::unique_ptr<LogEntry[]>, kMaximumLogLines / kLogBlockLines> lineBlocks{};
	std::vector<std::wstring> paintedRows;
	int paintedLineHeight = 0;
	int paintedColumns = 0;
	bool paintedCursor = false;
	size_t lineHead = 0;
	size_t lineCount = 0;
	HDC memoryDC = nullptr;
	HBITMAP dib = nullptr;
	HGDIOBJ originalBitmap = nullptr;
	void *pixels = nullptr;
	int dibWidth = 0;
	int dibHeight = 0;
	std::vector<std::string> commandHistory;
	std::wstring input;
	size_t historyPosition = 0;
	size_t scrollOffset = 0;
	bool active = false;
	bool overlayVisible = false;
	bool cursorVisible = true;
	bool busy = false;
	std::atomic<bool> refreshPending{false};
	std::chrono::steady_clock::time_point epoch = std::chrono::steady_clock::now();
};

ConsoleState console;

LogEntry &logEntryAt(size_t index)
{
    auto &block = console.lineBlocks[index / kLogBlockLines];
    if (!block) block = std::make_unique<LogEntry[]>(kLogBlockLines);
    return block[index % kLogBlockLines];
}

int overlayHeight(int clientHeight)
{
    const int requested = config.value("consoleMaxHeight", 480);
    return requested <= 0 ? clientHeight : (std::min)(clientHeight, (std::max)(requested, 120));
}

std::string trim(std::string value)
{
	auto whitespace = [](unsigned char ch) { return std::isspace(ch) != 0; };
	while (!value.empty() && whitespace(static_cast<unsigned char>(value.front())))
		value.erase(value.begin());
	while (!value.empty() && whitespace(static_cast<unsigned char>(value.back())))
		value.pop_back();
	return value;
}

std::string upper(std::string value)
{
	std::ranges::transform(value, value.begin(), [](unsigned char ch)
	{
		return static_cast<char>(std::toupper(ch));
	});
	return value;
}

bool safeResourceToken(std::string_view token)
{
	return !token.empty() && std::ranges::all_of(token, [](unsigned char ch)
	{
		return std::isalnum(ch) || ch == '_' || ch == '-';
	});
}

std::wstring widen(std::string_view text)
{
	if (text.empty())
		return {};
	const int count = MultiByteToWideChar(CP_UTF8, 0, text.data(),
		static_cast<int>(text.size()), nullptr, 0);
	if (count <= 0)
		return std::wstring(text.begin(), text.end());
	std::wstring result(static_cast<size_t>(count), L'\0');
	MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()),
		result.data(), count);
	return result;
}

std::string narrow(std::wstring_view text)
{
	if (text.empty())
		return {};
	const int count = WideCharToMultiByte(CP_UTF8, 0, text.data(),
		static_cast<int>(text.size()), nullptr, 0, nullptr, nullptr);
	if (count <= 0)
		return std::string(text.begin(), text.end());
	std::string result(static_cast<size_t>(count), '\0');
	WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()),
		result.data(), count, nullptr, nullptr);
	return result;
}

void requestRefresh()
{
	// Producers touch only the atomic flag. HWND/visibility belong to the UI
	// thread, which consumes this flag at most once per refresh timer tick.
	console.refreshPending.store(true, std::memory_order_release);
}

std::vector<std::wstring> wrappedLogLines(int characterColumns, int visibleRows)
{
	std::vector<std::wstring> result;
	if (visibleRows <= 0)
		return result;
	const size_t width = static_cast<size_t>((std::max)(characterColumns, 1));
	const size_t wanted = static_cast<size_t>(visibleRows);
	result.reserve(wanted);
	std::lock_guard<std::mutex> lock(console.linesMutex);
	// Walk from the tail. At the live prompt only the visible lines are widened
	// and wrapped, independent of the amount of retained scrollback.
	size_t skip = console.scrollOffset;
	size_t rowsSeen = 0;
	for (size_t back = 0; back < console.lineCount; ++back)
	{
		const auto &entry = logEntryAt((console.lineHead + kMaximumLogLines - 1 - back) % kMaximumLogLines);
		const std::wstring wide = widen({entry.text.data(), entry.length});
		const size_t rows = (std::max)(size_t{1}, (wide.size() + width - 1) / width);
		rowsSeen += rows;
		for (size_t row = rows; row > 0; --row)
		{
			if (skip) { --skip; continue; }
			result.push_back(wide.substr((row - 1) * width, width));
			if (result.size() == wanted)
			{
				std::ranges::reverse(result);
				return result;
			}
		}
	}
	// Clamp overscroll and refill the oldest visible window on the next tick.
	const size_t maxOffset = rowsSeen > wanted ? rowsSeen - wanted : 0;
	if (console.scrollOffset > maxOffset)
	{
		console.scrollOffset = maxOffset;
		requestRefresh();
	}
	std::ranges::reverse(result);
	return result;
}

void releaseOverlayBitmap()
{
	if (console.memoryDC)
	{
		SelectObject(console.memoryDC, console.originalBitmap);
		DeleteDC(console.memoryDC);
	}
	if (console.dib) DeleteObject(console.dib);
	console.memoryDC = nullptr;
	console.dib = nullptr;
	console.pixels = nullptr;
	console.dibWidth = console.dibHeight = 0;
}

void repairOverlayAlpha(uint32_t *pixels, size_t count)
{
	const __m128i rgbMask = _mm_set1_epi32(0x00ffffff);
	const __m128i opaqueAlpha = _mm_set1_epi32(-16777216);
	const __m128i backgroundAlpha = _mm_set1_epi32(-2147483647 - 1);
	const __m128i zero = _mm_setzero_si128();
	size_t i = 0;
	for (; count - i >= 4; i += 4)
	{
		const __m128i rgb = _mm_and_si128(
			_mm_loadu_si128(reinterpret_cast<const __m128i *>(pixels + i)), rgbMask);
		const __m128i black = _mm_cmpeq_epi32(rgb, zero);
		const __m128i alpha = _mm_or_si128(
			_mm_and_si128(black, backgroundAlpha),
			_mm_andnot_si128(black, opaqueAlpha));
		_mm_storeu_si128(reinterpret_cast<__m128i *>(pixels + i), _mm_or_si128(rgb, alpha));
	}
	for (; i < count; ++i)
		pixels[i] = (pixels[i] & 0x00ffffffu) ? (pixels[i] | 0xff000000u) : 0x80000000u;
}

void renderOverlay()
{
    if (!console.overlay || !console.owner || !console.overlayVisible) return;
    RECT client{};
    GetClientRect(console.owner, &client);
    const int width = client.right - client.left;
    const int height = overlayHeight(client.bottom - client.top);
    if (width <= 0 || height <= 0) return;
    HDC screen = GetDC(nullptr);
    bool fullPaint = !console.memoryDC || console.dibWidth != width || console.dibHeight != height;
    if (fullPaint)
    {
        releaseOverlayBitmap();
        console.memoryDC = CreateCompatibleDC(screen);
        BITMAPINFO bitmap{};
        bitmap.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bitmap.bmiHeader.biWidth = width;
        bitmap.bmiHeader.biHeight = -height;
        bitmap.bmiHeader.biPlanes = 1;
        bitmap.bmiHeader.biBitCount = 32;
        bitmap.bmiHeader.biCompression = BI_RGB;
        console.dib = CreateDIBSection(console.memoryDC, &bitmap, DIB_RGB_COLORS,
            &console.pixels, nullptr, 0);
        if (!console.memoryDC || !console.dib || !console.pixels)
        {
            releaseOverlayBitmap();
            ReleaseDC(nullptr, screen);
            return;
        }
        console.originalBitmap = SelectObject(console.memoryDC, console.dib);
        console.dibWidth = width;
        console.dibHeight = height;
    }
    HDC memory = console.memoryDC;
    auto *pixels = static_cast<uint32_t *>(console.pixels);
    const HGDIOBJ oldFont = SelectObject(memory, console.font);
    SetBkMode(memory, TRANSPARENT);
    SetTextColor(memory, RGB(255, 255, 255));
    TEXTMETRIC metrics{};
    GetTextMetrics(memory, &metrics);
    const int cellWidth = (std::max)(metrics.tmAveCharWidth, 1L);
    const int lineHeight = (std::max)(metrics.tmHeight + metrics.tmExternalLeading, 1L);
    constexpr int padding = 8;
    const int columns = (std::max)((width - padding * 2) / cellWidth, 1);
    const int visibleRows = (std::max)((height - padding * 2) / lineHeight - 1, 0);
    auto rows = wrappedLogLines(columns, visibleRows);
    rows.resize(static_cast<size_t>(visibleRows));
    rows.push_back(L"] " + console.input);
    fullPaint |= console.paintedLineHeight != lineHeight || console.paintedColumns != columns ||
        console.paintedRows.size() != rows.size();
    if (fullPaint)
        std::fill_n(pixels, static_cast<size_t>(width) * height, 0x80000000u);
    static std::vector<std::pair<int, int>> dirtyBands;
    dirtyBands.clear();
    RECT dirty{0, height, width, 0};
    if (fullPaint) dirty = {0, 0, width, height};
    for (size_t row = 0; row < rows.size(); ++row)
    {
        const bool inputRow = row + 1 == rows.size();
        if (!fullPaint && rows[row] == console.paintedRows[row] &&
            (!inputRow || console.cursorVisible == console.paintedCursor)) continue;
        const int y = inputRow ? height - padding - lineHeight : padding + static_cast<int>(row) * lineHeight;
        const int top = (std::max)(0, y);
        const int bottom = (std::min)(height, y + lineHeight);
        if (bottom <= top) continue;
        std::fill_n(pixels + static_cast<size_t>(top) * width,
            static_cast<size_t>(bottom - top) * width, 0x80000000u);
        TextOutW(memory, padding, y, rows[row].data(), static_cast<int>(rows[row].size()));
        if (inputRow && console.cursorVisible)
        {
            const int x = (std::min)(padding + static_cast<int>(rows[row].size()) * cellWidth,
                width - padding - cellWidth);
            RECT cursor{x, y, x + cellWidth, y + metrics.tmHeight};
            FillRect(memory, &cursor, static_cast<HBRUSH>(GetStockObject(WHITE_BRUSH)));
        }
        dirtyBands.emplace_back(top, bottom);
        dirty.top = (std::min<LONG>)(dirty.top, top);
        dirty.bottom = (std::max<LONG>)(dirty.bottom, bottom);
    }
    // Flush batched GDI text before the CPU repairs the DIB's alpha bytes.
    GdiFlush();
    for (const auto &[top, bottom] : dirtyBands)
        repairOverlayAlpha(pixels + static_cast<size_t>(top) * width,
            static_cast<size_t>(bottom - top) * width);
    if (dirty.bottom > dirty.top)
    {
        POINT destination{};
        ClientToScreen(console.owner, &destination);
        SIZE size{width, height};
        POINT source{};
        BLENDFUNCTION blend{AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};
        UPDATELAYEREDWINDOWINFO update{};
        update.cbSize = sizeof(update);
        update.hdcDst = screen;
        update.pptDst = &destination;
        update.psize = &size;
        update.hdcSrc = memory;
        update.pptSrc = &source;
        update.pblend = &blend;
        update.dwFlags = ULW_ALPHA;
        update.prcDirty = &dirty;
        if (UpdateLayeredWindowIndirect(console.overlay, &update))
        {
            console.paintedRows = std::move(rows);
            console.paintedLineHeight = lineHeight;
            console.paintedColumns = columns;
            console.paintedCursor = console.cursorVisible;
        }
        else
        {
            console.paintedRows.clear();
            requestRefresh();
        }
    }
    SelectObject(memory, oldFont);
    ReleaseDC(nullptr, screen);
}

void setOverlayVisible(bool visible)
{
	console.overlayVisible = visible && console.active;
	if (!console.overlay)
		return;
	if (console.overlayVisible)
	{
		console.cursorVisible = true;
		syncGameConsoleOverlay();
		ShowWindow(console.overlay, SW_SHOWNOACTIVATE);
		SetWindowPos(console.overlay, HWND_TOP, 0, 0, 0, 0,
			SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
		requestRefresh();
	}
	else
	{
		ShowWindow(console.overlay, SW_HIDE);
	}
}

void commandList(std::string archive)
{
	archive = upper(trim(std::move(archive)));
	if (!safeResourceToken(archive))
	{
		consoleLog("CONSOLE", "usage: list <RL/GJD archive>, for example: list FH");
		return;
	}
	const auto rlPath = assetPath(archive + ".RL");
	const auto entries = parseRLFile(rlPath);
	if (!entries)
	{
		consoleLogf("CONSOLE", "list {} failed: {}", archive, entries.error());
		return;
	}
	std::vector<std::string> names;
	for (const auto &entry : *entries)
	{
		const auto &filename = entry.filename;
		const std::string extension = filename.size() >= 4
			? upper(filename.substr(filename.size() - 4)) : std::string{};
		if (extension == ".VDX")
			names.push_back(filename);
	}
	consoleLogf("CONSOLE", "{} contains {} VDX resource(s):", archive, names.size());
	for (const auto &name : names)
		consoleLog("VDX", name);
}

struct ConsolePlaybackSnapshot
{
	bool raycastEnabled = false;
	std::string currentRoom;
	std::string previousRoom;
	std::string currentView;
	std::string previousView;
	size_t currentFrame = 0;
	AnimationState animation;
	AnimationState transientAnimation;
	FrameTiming timing;
	bool foregroundActive = false;
	std::chrono::steady_clock::time_point started;

	ConsolePlaybackSnapshot()
		: raycastEnabled(state.raycast.enabled),
		  currentRoom(state.current_room), previousRoom(state.previous_room),
		  currentView(state.current_view), previousView(state.previous_view),
		  currentFrame(state.currentFrameIndex), animation(state.animation),
		  transientAnimation(state.transient_animation),
		  timing(state.frameTiming), foregroundActive(state.grvForegroundActive),
		  started(std::chrono::steady_clock::now()) {}

	void restore() const
	{
		const auto pausedFor = std::chrono::steady_clock::now() - started;
		state.raycast.enabled = raycastEnabled;
		state.current_room = currentRoom;
		state.previous_room = previousRoom;
		state.current_view = currentView;
		state.previous_view = previousView;
		state.currentFrameIndex = currentFrame;
		state.animation = animation;
		if (state.animation.lastFrameTime.time_since_epoch().count() != 0)
			state.animation.lastFrameTime += pausedFor;
		state.transient_animation = transientAnimation;
		if (state.transient_animation.lastFrameTime.time_since_epoch().count() != 0)
			state.transient_animation.lastFrameTime += pausedFor;
		state.frameTiming = timing;
		state.frameTiming.dirtyFrame = true;
		state.grvForegroundActive = foregroundActive;
	}
};

void commandPlay(std::string resource)
{
	if (state.pcm_playing)
	{
		consoleLog("CONSOLE",
			"play refused while engine PCM is active; wait for it to finish so the saved state remains exact");
		return;
	}
	resource = trim(std::move(resource));
	std::ranges::replace(resource, '\\', '/');
	const auto slash = resource.find('/');
	if (slash == std::string::npos || resource.find('/', slash + 1) != std::string::npos)
	{
		consoleLog("CONSOLE", "usage: play <archive>/<VDX>, for example: play FH/f_1bc");
		return;
	}
	std::string archive = upper(resource.substr(0, slash));
	std::string name = resource.substr(slash + 1);
	if (name.size() > 4 && upper(name.substr(name.size() - 4)) == ".VDX")
		name.resize(name.size() - 4);
	if (!safeResourceToken(archive) || !safeResourceToken(name))
	{
		consoleLog("CONSOLE", "play accepts one archive and one VDX name only");
		return;
	}

	consoleLogf("CONSOLE", "saving engine state; loading {}/{}", archive, name);
	auto loaded = loadSingleVDX(archive, name);
	if (!loaded)
	{
		consoleLogf("CONSOLE", "play {}/{} failed: {}", archive, name, loaded.error());
		return;
	}

	const ConsolePlaybackSnapshot snapshot;
	console.busy = true;
	setOverlayVisible(false);
	state.raycast.enabled = false;
	state.grvForegroundActive = false;
	state.frameTiming.dirtyFrame = true;
	try
	{
		consoleLogf("ENGINE", "console VDX playback begin: {}/{}", archive, name);
		vdxPlayUnskippable(archive + "/" + name + ".VDX", &*loaded);
		consoleLogf("ENGINE", "console VDX playback complete: {}/{}", archive, name);
	}
	catch (const std::exception &error)
	{
		consoleLogf("CONSOLE", "play {}/{} failed during decode: {}", archive, name, error.what());
	}
	snapshot.restore();
	maybeRenderFrame(true);
	console.busy = false;
	console.active = true;
	console.scrollOffset = 0;
	setOverlayVisible(true);
}

void commandHelp()
{
	consoleLog("CONSOLE", "TRACE GRV|VDX|ALL [ON|OFF] toggles verbose trace; LOG ON|OFF toggles event logging");
	consoleLog("CONSOLE", "+------------------------------------------------------------+");
	consoleLog("CONSOLE", "|              V64TNG DEBUG CONSOLE HELP                    |");
	consoleLog("CONSOLE", "+------------------------------------------------------------+");
	consoleLog("CONSOLE", "  HELP");
	consoleLog("CONSOLE", "      Show this command reference. Command names ignore case.");
	consoleLog("CONSOLE", "");
	consoleLog("CONSOLE", "  LIST <archive>");
	consoleLog("CONSOLE", "      List VDX resources in an RL/GJD archive.");
	consoleLog("CONSOLE", "      Example: LIST FH");
	consoleLog("CONSOLE", "");
	consoleLog("CONSOLE", "  PLAY <archive>/<vdx>");
	consoleLog("CONSOLE", "      Preview one VDX and restore the current game state.");
	consoleLog("CONSOLE", "      The .VDX suffix is optional.");
	consoleLog("CONSOLE", "      Example: PLAY INTRO/rolmid");
	consoleLog("CONSOLE", "");
	consoleLog("CONSOLE", "  SOLVE");
	consoleLog("CONSOLE", "      Run the active puzzle success sequence (console only).");
	consoleLog("CONSOLE", "");
	consoleLog("CONSOLE", "  CONSOLE KEYS");
	consoleLog("CONSOLE", "      ~          open/close console");
	consoleLog("CONSOLE", "      Up/Down    command history");
	consoleLog("CONSOLE", "      PgUp/PgDn  scroll output");
	consoleLog("CONSOLE", "      Home/End   oldest/newest output");
	consoleLog("CONSOLE", "+------------------------------------------------------------+");
}

void executeCommand(std::string command)
{
	command = trim(std::move(command));
	if (command.empty())
		return;
	consoleLogf("INPUT", "] {}", command);
	const auto separator = command.find_first_of(" \t");
	const std::string verb = upper(command.substr(0, separator));
	const std::string argument = separator == std::string::npos
		? std::string{} : trim(command.substr(separator + 1));
	if (verb == "HELP")
		commandHelp();
	else if (verb == "TRACE")
	{
		const std::string option = upper(argument);
		const auto space = option.find(' ');
		const auto category = option.substr(0, space);
		const auto value = space == std::string::npos ? "ON" : option.substr(space + 1);
		const unsigned mask = category == "GRV" ? 1u : category == "VDX" ? 2u : category == "ALL" ? 3u : 0u;
		if (!mask || (value != "ON" && value != "OFF"))
			consoleLog("CONSOLE", "usage: TRACE GRV|VDX|ALL [ON|OFF]");
		else
		{
			if (value == "ON") traceMask.fetch_or(mask, std::memory_order_relaxed);
			else traceMask.fetch_and(~mask, std::memory_order_relaxed);
			consoleLogf("CONSOLE", "trace {} {}", category, value);
		}
	}
	else if (verb == "LOG")
	{
		const auto value = upper(argument);
		if (value == "ON" || value == "OFF")
		{
			loggingEnabled.store(value == "ON", std::memory_order_relaxed);
			requestRefresh();
		}
		else consoleLog("CONSOLE", "usage: LOG ON|OFF");
	}
	else if (verb == "LIST")
		commandList(argument);
	else if (verb == "SOLVE")
	{
		if (!argument.empty())
			consoleLog("CONSOLE", "usage: SOLVE");
		else
		{
			console.busy = true;
			console.active = false;
			setOverlayVisible(false);
			try { grvConsoleSolve(); }
			catch (const std::exception &error)
			{
				consoleLogf("CONSOLE", "solve playback failed: {}", error.what());
			}
			console.busy = false;
		}
	}
	else if (verb == "PLAY")
		commandPlay(argument);
	else
		consoleLogf("CONSOLE", "unknown command '{}'; type HELP for commands", command);
}

LRESULT CALLBACK OverlayProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam)
{
	switch (message)
	{
	case WM_NCHITTEST:
		return HTTRANSPARENT;
	case WM_TIMER:
		if (wParam == kRefreshTimer)
		{
			if (console.overlayVisible && console.refreshPending.exchange(false, std::memory_order_acq_rel))
				renderOverlay();
			return 0;
		}
		if (wParam == kBlinkTimer && console.overlayVisible)
		{
			console.cursorVisible = !console.cursorVisible;
			renderOverlay();
			return 0;
		}
		break;
	case WM_ERASEBKGND:
		return 1;
	default:
		break;
	}
	return DefWindowProc(hwnd, message, wParam, lParam);
}
} // namespace

void initializeGameConsole(HWND owner)
{
	console.owner = owner;
	console.font = static_cast<HFONT>(GetStockObject(SYSTEM_FIXED_FONT));
	WNDCLASSEXW windowClass{};
	windowClass.cbSize = sizeof(windowClass);
	windowClass.lpfnWndProc = OverlayProc;
	windowClass.hInstance = GetModuleHandle(nullptr);
	windowClass.lpszClassName = kOverlayClass;
	windowClass.hCursor = LoadCursor(nullptr, IDC_ARROW);
	RegisterClassExW(&windowClass);
	console.overlay = CreateWindowExW(
		WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW,
		kOverlayClass, L"", WS_POPUP, 0, 0, 1, 1, owner, nullptr,
		GetModuleHandle(nullptr), nullptr);
	if (!console.overlay)
		throw std::runtime_error("Failed to create the in-game console overlay");
	SetTimer(console.overlay, kBlinkTimer, kBlinkMilliseconds, nullptr);
	SetTimer(console.overlay, kRefreshTimer, kRefreshMilliseconds, nullptr);
	consoleLog("ENGINE", "v64tng console initialized; press ~ to toggle; type HELP for commands");
}

void shutdownGameConsole()
{
	if (console.overlay)
	{
		KillTimer(console.overlay, kBlinkTimer);
		KillTimer(console.overlay, kRefreshTimer);
		DestroyWindow(console.overlay);
		console.overlay = nullptr;
	}
	releaseOverlayBitmap();
	console.owner = nullptr;
}

void syncGameConsoleOverlay()
{
	if (!console.overlay || !console.owner)
		return;
	RECT client{};
	GetClientRect(console.owner, &client);
	POINT point{client.left, client.top};
	ClientToScreen(console.owner, &point);
	SetWindowPos(console.overlay, HWND_TOP, point.x, point.y,
		client.right - client.left, overlayHeight(client.bottom - client.top),
		SWP_NOACTIVATE |
			(console.overlayVisible ? static_cast<UINT>(SWP_SHOWWINDOW) : UINT{0}));
	requestRefresh();
}

void toggleGameConsole()
{
	console.active = !console.active;
	console.scrollOffset = 0;
	console.cursorVisible = true;
	setOverlayVisible(console.active);
	consoleLog("INPUT", console.active ? "console opened" : "console closed");
}

void openGameConsole()
{
	console.active = true;
	console.scrollOffset = 0;
	setOverlayVisible(true);
}

bool gameConsoleActive()
{
	return console.active;
}

bool gameConsoleKeyDown(WPARAM key)
{
	if (!console.active)
		return false;
	switch (key)
	{
	case VK_PRIOR:
		console.scrollOffset += 10;
		requestRefresh();
		return true;
	case VK_NEXT:
		console.scrollOffset = console.scrollOffset > 10 ? console.scrollOffset - 10 : 0;
		requestRefresh();
		return true;
	case VK_HOME:
		console.scrollOffset = kMaximumLogLines;
		requestRefresh();
		return true;
	case VK_END:
		console.scrollOffset = 0;
		requestRefresh();
		return true;
	case VK_UP:
		if (!console.commandHistory.empty())
		{
			if (console.historyPosition == 0)
				console.historyPosition = console.commandHistory.size();
			if (console.historyPosition > 0)
				--console.historyPosition;
			console.input = widen(console.commandHistory[console.historyPosition]);
			requestRefresh();
		}
		return true;
	case VK_DOWN:
		if (console.historyPosition < console.commandHistory.size())
			++console.historyPosition;
		console.input = console.historyPosition < console.commandHistory.size()
			? widen(console.commandHistory[console.historyPosition]) : std::wstring{};
		requestRefresh();
		return true;
	default:
		return true; // Consume every gameplay key while the console owns input.
	}
}

bool gameConsoleChar(wchar_t character)
{
	if (!console.active)
		return false;
	if (character == L'`' || character == L'~')
		return true; // WM_KEYDOWN already performed the absolute OEM_3 toggle.
	if (console.busy)
		return true;
	if (character == L'\r')
	{
		const std::string command = narrow(console.input);
		console.input.clear();
		if (!trim(command).empty())
		{
			console.commandHistory.push_back(command);
			console.historyPosition = console.commandHistory.size();
		}
		console.scrollOffset = 0;
		executeCommand(command);
		requestRefresh();
		return true;
	}
	if (character == L'\b')
	{
		if (!console.input.empty())
			console.input.pop_back();
		requestRefresh();
		return true;
	}
	if (character >= L' ' && character != 0x7f)
	{
		console.input.push_back(character);
		console.scrollOffset = 0;
		requestRefresh();
	}
	return true;
}

bool gameConsoleMouseWheel(short delta)
{
	if (!console.active)
		return false;
	if (delta > 0)
		console.scrollOffset += 3;
	else
		console.scrollOffset = console.scrollOffset > 3 ? console.scrollOffset - 3 : 0;
	requestRefresh();
	return true;
}

bool consoleWants(std::string_view category)
{
	if (category == "CONSOLE" || category == "INPUT")
		return true;
	if (!loggingEnabled.load(std::memory_order_relaxed))
		return false;
	const unsigned mask = category == "GRV_TRACE" ? 1u : category == "VDX_TRACE" ? 2u : 0u;
	return !mask || (traceMask.load(std::memory_order_relaxed) & mask) != 0;
}

void consoleLog(std::string_view category, std::string_view message)
{
	if (!consoleWants(category))
		return;
	const auto elapsed = std::chrono::duration<double>(
		std::chrono::steady_clock::now() - console.epoch).count();
	std::lock_guard<std::mutex> lock(console.linesMutex);
	size_t start = 0;
	do
	{
		const size_t newline = message.find('\n', start);
		const size_t end = newline == std::string_view::npos ? message.size() : newline;
		size_t offset = start;
		do
		{
			auto &entry = logEntryAt(console.lineHead);
			const auto prefix = std::format_to_n(entry.text.data(), kLogLineBytes,
				"[{:010.3f}] [{:>8}] ", elapsed, category);
			const size_t prefixSize = (std::min)(static_cast<size_t>(prefix.size), kLogLineBytes - 4);
			size_t count = (std::min)(end - offset, kLogLineBytes - prefixSize);
			// Split long messages without cutting a UTF-8 continuation sequence.
			if (offset + count < end)
				while (count && (static_cast<unsigned char>(message[offset + count]) & 0xc0) == 0x80)
					--count;
			if (!count && offset < end)
				count = (std::min)(end - offset, kLogLineBytes - prefixSize);
			std::ranges::copy(message.substr(offset, count), entry.text.begin() + prefixSize);
			entry.length = static_cast<uint16_t>(prefixSize + count);
			console.lineHead = (console.lineHead + 1) % kMaximumLogLines;
			console.lineCount = (std::min)(console.lineCount + 1, kMaximumLogLines);
			offset += count;
		} while (offset < end);
		if (newline == std::string_view::npos)
			break;
		start = newline + 1;
	} while (start <= message.size());
	requestRefresh();
}
