#include "lzss.h"

#include <algorithm>
#include <cstring>

std::expected<size_t, std::string> lzssDecompressInto(
    std::span<const uint8_t> input, uint8_t lengthMask, uint8_t lengthBits,
    std::vector<uint8_t> &scratch, size_t maximumOutput)
{
    if (lengthBits == 0 || lengthBits > 8)
        return std::unexpected("Invalid LZSS length bit count");

    size_t size = 0;
    auto ensure = [&](size_t count) {
        if (count <= scratch.size())
            return;
        const size_t grown = scratch.size() > maximumOutput / 2
            ? maximumOutput : scratch.size() * 2;
        scratch.resize((std::max)(count, grown));
    };
    // Retain the high-water allocation and initialized size across chunks.
    // Only the returned prefix contains this chunk's decoded bytes.
    size_t pos = 0;
    while (pos < input.size())
    {
        uint8_t flags = input[pos++];
        for (int bit = 0; bit < 8 && pos < input.size(); ++bit, flags >>= 1)
        {
            if (flags & 1)
            {
                if (size == maximumOutput)
                    return std::unexpected("LZSS output exceeds safety limit");
                ensure(size + 1);
                scratch[size++] = input[pos++];
                continue;
            }
            if (input.size() - pos < 2)
                return std::unexpected("Truncated LZSS back-reference");
            const unsigned token = input[pos] | (unsigned(input[pos + 1]) << 8);
            pos += 2;
            if (!token)
                return size;

            size_t length = (token & lengthMask) + 3u;
            if (length > maximumOutput - size)
                return std::unexpected("LZSS output exceeds safety limit");
            size_t distance = token >> lengthBits;
            if (!distance)
                distance = size_t{1} << (16 - lengthBits);
            ensure(size + length);
            uint8_t *out = scratch.data();
            // The native history starts zero-filled. A reference can start in
            // that history and then cross into bytes produced by this chunk.
            if (distance > size)
            {
                const size_t zeros = (std::min)(distance - size, length);
                std::memset(out + size, 0, zeros);
                size += zeros;
                length -= zeros;
            }
            if (!length)
                continue;
            if (distance >= length)
                std::memcpy(out + size, out + size - distance, length);
            else if (distance == 1)
                std::memset(out + size, out[size - 1], length);
            else
                for (size_t copied = 0; copied < length;)
                {
                    const size_t count = (std::min)(distance, length - copied);
                    std::memcpy(out + size + copied, out + size + copied - distance, count);
                    copied += count;
                }
            size += length;
        }
    }
    return std::unexpected("LZSS stream has no end marker");
}

std::expected<std::vector<uint8_t>, std::string> lzssDecompressChecked(
    std::span<const uint8_t> input, uint8_t lengthMask, uint8_t lengthBits,
    size_t maximumOutput)
{
    std::vector<uint8_t> output;
    const auto size = lzssDecompressInto(input, lengthMask, lengthBits, output, maximumOutput);
    if (!size)
        return std::unexpected(size.error());
    output.resize(*size);
    return output;
}
