#pragma once

#include <format>
#include <string_view>
#include <utility>

// Trace categories are opt-in; the check is safe on worker threads.
bool consoleWants(std::string_view category);
void consoleLog(std::string_view category, std::string_view message);

template <typename Build>
void consoleLogLazy(std::string_view category, Build &&build)
{
    if (consoleWants(category))
        consoleLog(category, std::forward<Build>(build)());
}

template <typename... Args>
void consoleLogf(
	std::string_view category,
	std::format_string<Args...> format,
	Args &&...args)
{
	if (consoleWants(category))
		consoleLog(category, std::format(format, std::forward<Args>(args)...));
}

