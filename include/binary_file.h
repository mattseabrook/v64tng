#pragma once

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <limits>
#include <stdexcept>
#include <vector>

inline std::vector<uint8_t> readBinaryFile(const std::filesystem::path &path,
    size_t maximumBytes = (std::numeric_limits<size_t>::max)())
{
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file) throw std::runtime_error("Cannot open " + path.string());
    const auto size = file.tellg();
    if (size < 0 || static_cast<uintmax_t>(size) > maximumBytes ||
        static_cast<uintmax_t>(size) > static_cast<uintmax_t>((std::numeric_limits<std::streamsize>::max)()))
        throw std::runtime_error("Invalid file size: " + path.string());
    std::vector<uint8_t> bytes(static_cast<size_t>(size));
    if (!file.seekg(0) || (!bytes.empty() &&
        !file.read(reinterpret_cast<char *>(bytes.data()), static_cast<std::streamsize>(bytes.size()))))
        throw std::runtime_error("Cannot read " + path.string());
    return bytes;
}
