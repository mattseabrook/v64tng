#include "vdx_stream.h"
#include <cassert>
#include <chrono>
#include <iostream>
#include <thread>

int main()
{
    for (int run = 0; run < 400; ++run) {
        VDXFile source;
        source.filename = "thread-stress";
        source.rawData = {1, 0, 1, 0, 1, 0, 1, 2, 3, 4, 5, 6, 1, 0, 0x55, 0xaa};
        source.chunks.push_back({0x20, 0, 16, 0, 0, source.rawData});
        for (int i = 0; i < 40; ++i) source.chunks.push_back({0, 0, 0, 0, 0, {}});
        VDXStreamDecoder stream(source);
        if (run % 3 == 0) {
            size_t frames = 0;
            while (stream.decodeNextFrame()) {
                assert(source.width == 4 && source.height == 4);
                assert(source.frameData.front()->size() == 48);
                ++frames;
                if (frames % 5 == 0) std::this_thread::yield();
            }
            assert(frames == 41);
        } else if (run % 3 == 1) {
            assert(stream.decodeNextFrame());
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        // Other runs cancel immediately, including before first publication.
    }
    std::cout << "400 streaming queue drain/cancel stress runs passed\n";
}
