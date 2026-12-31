// main.cpp

/*
 * v64tng.exe - GROOVIE 2025
 *
 * Game Engine Re-creation for the 7th Guest.
 *
 * Author: Matt Seabrook
 * Email: info@mattseabrook.net
 * Website: www.mattseabrook.net
 *
 * MIT License
 *
 * Copyright (c) 2025 Matt Seabrook
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy
 * of this software and associated documentation files (the "Software"), to deal
 * in the Software without restriction, including without limitation the rights
 * to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
 * copies of the Software, and to permit persons to whom the Software is
 * furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in all
 * copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
 * AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
 * OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
 * SOFTWARE.
 */

#include <print>
#include <cstdio>
#include <vector>
#include <string>
#include <stdexcept>

#include "config.h"
#include "system.h"
#include "game.h"

#ifdef _WIN32
#include <io.h>
#include <windows.h>
#include "update.h"
#endif

//
// Platform-independent argument handling
//
std::vector<std::string> get_args(int argc, char *argv[])
{
	std::vector<std::string> args;
	args.reserve(argc);
	for (int i = 0; i < argc; ++i)
	{
		args.emplace_back(argv[i]);
	}
	return args;
}

//
// Convert Windows wide args to UTF-8
//
#ifdef _WIN32
std::vector<std::string> get_args_windows()
{
	int argc;
	LPWSTR *wargv = CommandLineToArgvW(GetCommandLineW(), &argc);
	if (!wargv)
		return {};

	std::vector<std::string> args;
	args.reserve(argc);

	for (int i = 0; i < argc; ++i)
	{
		int length = WideCharToMultiByte(CP_UTF8, 0, wargv[i], -1, nullptr, 0, nullptr, nullptr);
		if (length > 0)
		{
			std::string arg(length, '\0');
			WideCharToMultiByte(CP_UTF8, 0, wargv[i], -1, arg.data(), length, nullptr, nullptr);
			arg.pop_back();
			args.push_back(arg);
		}
	}

	LocalFree(wargv);
	return args;
}

static void prepareDetachedOutput(FILE *stream)
{
	const int fd = _fileno(stream);
	const DWORD type = fd >= 0
		? GetFileType(reinterpret_cast<HANDLE>(_get_osfhandle(fd))) : FILE_TYPE_UNKNOWN;
	// Console handles stop working after FreeConsole. Files and pipes survive it.
	if (type == FILE_TYPE_DISK || type == FILE_TYPE_PIPE)
		return;

	FILE *sink = nullptr;
	if (freopen_s(&sink, "NUL", "w", stream) != 0)
		throw std::runtime_error("Failed to prepare output for detached game launch");
}
#endif

////////////////////////////////////////////////////////////////////////
// MAIN ENTRY POINT
////////////////////////////////////////////////////////////////////////
// A console subsystem executable uses the CRT's normal startup and standard
// streams. The ! path detaches before opening the Win32/Vulkan UI in this
// process.
#ifdef _WIN32
int main()
#else
int main(int argc, char *argv[])
#endif
{
#ifdef _WIN32
	bool directGameLaunch = false;
#endif
	try
	{
#ifdef _WIN32
		auto args = get_args_windows();
		if (const auto updateResult = handleUpdateStartup(args)) return *updateResult;
#else
		const std::vector<std::string> args = get_args(argc, argv);
#endif
		if (args.empty()) throw std::runtime_error("Cannot read command line");
		if (args.size() > 1 && (args.size() != 2 || args[1] != "!"))
			throw std::runtime_error("Usage: v64tng.exe [!]");

		load_config("config.json");
		DetectCPUFeatures();
#ifdef _WIN32
		SetBestSIMDLevel();
		if (args.size() == 1)
		{
			if (ShowSystemInfoWindow()) init();
			return 0;
		}
#endif
		if (args.size() > 1 && args[1] == "!")
		{
#ifdef _WIN32
			// Release this process's console connection before starting the GUI.
			// A console shared with the calling shell remains owned by that shell.
			directGameLaunch = true;
			std::fflush(stdout);
			std::fflush(stderr);
			prepareDetachedOutput(stdout);
			prepareDetachedOutput(stderr);
			if (!FreeConsole())
				throw std::runtime_error("Failed to detach from the console");
#endif
			init();
			return 0;
		}
		return 0;
	}
	catch (const std::exception &e)
	{
#ifdef _WIN32
		if (directGameLaunch) MessageBoxA(nullptr, e.what(), "Fatal Error", MB_OK | MB_ICONERROR);
		else
#endif
		std::println(stderr, "ERROR: {}", e.what());
		return 1;
	}
	catch (...)
	{
#ifdef _WIN32
		if (directGameLaunch) MessageBoxA(nullptr, "Unknown fatal error", "Fatal Error", MB_OK | MB_ICONERROR);
		else
#endif
		std::println(stderr, "ERROR: Unknown fatal error");
		return 1;
	}
}
