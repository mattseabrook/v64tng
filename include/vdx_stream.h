#pragma once

#include <memory>
#include "vdx.h"

// Standalone and context-snapshotted GRV playback. Source bytes must remain alive
// until destruction. Eight ordered indexed frames are decoded ahead; the main
// thread publishes indices directly or materializes the RGB compatibility surface.
class VDXStreamDecoder
{
public:
    explicit VDXStreamDecoder(VDXFile &source);
    ~VDXStreamDecoder();
    VDXStreamDecoder(const VDXStreamDecoder &) = delete;
    VDXStreamDecoder &operator=(const VDXStreamDecoder &) = delete;
    // The optional callback runs on the consumer thread between short waits.
    // Return false to cancel consumption (for example, after WM_QUIT).
    bool decodeNextFrame(const std::function<bool()> &pumpEvents = {});
    size_t totalFrames = 0;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
