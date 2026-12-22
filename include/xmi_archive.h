#pragma once

#include "assets.h"
#include "gjd.h"
#include "rl.h"
#include "xmi2mid.hpp"

// The archive mapping must outlive the returned view. Check the RL range
// before handing a bounded slice to XMI2MID, including on malformed indices.
inline std::span<const uint8_t> xmiEntry(
    const std::pair<std::shared_ptr<const uint8_t>, size_t> &archive, const RLEntry &entry)
{
    const auto &[data, size] = archive;
    if (entry.offset > size || entry.length > size - entry.offset)
        throw std::runtime_error("Invalid XMI.GJD entry: " + entry.filename);
    return {data.get() + entry.offset, entry.length};
}
