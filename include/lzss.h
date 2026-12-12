// lzss.h

#ifndef LZSS_H
#define LZSS_H

#include <vector>
#include <cstdint>
#include <string>
#include <span>
#include <expected>

// Scratch retains its high-water size; consume only the returned prefix.
// Repeated chunks allocate only when they exceed that high-water mark.
std::expected<size_t, std::string> lzssDecompressInto(
    std::span<const uint8_t> compressedData, uint8_t lengthMask, uint8_t lengthBits,
    std::vector<uint8_t> &scratch,
    size_t maximumOutput = 256u * 1024u * 1024u);

std::expected<std::vector<uint8_t>, std::string> lzssDecompressChecked(
    std::span<const uint8_t> compressedData, uint8_t lengthMask, uint8_t lengthBits,
    size_t maximumOutput = 256u * 1024u * 1024u);

#endif // LZSS_H
