#include "vdx.h"
#include "vdx_stream.h"
#include "grv.h"
#include "grv_runtime.h"
#include "gjd.h"
#include "rl.h"

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <stdexcept>

namespace {
uint64_t hash(std::span<const uint8_t> bytes, uint64_t value = 14695981039346656037ull)
{
    for (auto b : bytes) value = (value ^ b) * 1099511628211ull;
    return value;
}
uint64_t paletteHash(const std::array<RGBColor, 256> &palette)
{ return hash({reinterpret_cast<const uint8_t *>(palette.data()), sizeof(palette)}); }
std::filesystem::path findFile(const std::filesystem::path &root, std::string name)
{
    if (std::filesystem::exists(root / name)) return root / name;
    std::ranges::transform(name, name.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    for (const auto &entry : std::filesystem::directory_iterator(root)) {
        auto candidate = entry.path().filename().string();
        std::ranges::transform(candidate, candidate.begin(), [](unsigned char c) { return char(std::tolower(c)); });
        if (candidate == name) return entry.path();
    }
    return root / name;
}
}
int main(int argc, char **argv)
{
    if (argc < 2) return 2;
    const std::filesystem::path root = argv[1];
    const size_t limit = argc > 2 ? std::stoull(argv[2]) : 0;
    size_t clips = 0, frames = 0, streamClips = 0, errors = 0;
    double decodeSeconds = 0.0;
    const auto started = std::chrono::steady_clock::now();
    for (auto archive : grvArchives) {
        auto entries = parseRLFile(findFile(root, std::string(archive) + ".RL"));
        if (!entries) continue;
        auto mapping = mapFileReadOnly(findFile(root, std::string(archive) + ".GJD"));
        if (!mapping) continue;
        for (const auto &entry : *entries) {
            auto extension = std::filesystem::path(entry.filename).extension().string();
            std::ranges::transform(extension, extension.begin(), [](unsigned char c) { return char(std::toupper(c)); });
            if (extension != ".VDX") continue;
            if (limit && clips >= limit) break;
            ++clips;
            std::cout << archive << '/' << entry.filename << ' ';
            try {
                if (entry.offset > mapping->second || entry.length > mapping->second - entry.offset)
                    throw std::runtime_error("resource out of bounds");
                const std::span<const uint8_t> raw{mapping->first.get() + entry.offset, entry.length};
                const auto decodeStart = std::chrono::steady_clock::now();
                auto vdx = parseVDXFileBorrowed(entry.filename, raw, mapping->first);
                parseVDXChunks(vdx);
                decodeSeconds += std::chrono::duration<double>(
                    std::chrono::steady_clock::now() - decodeStart).count();
                uint64_t rgb = 0, indices = 0, palettes = 0;
                for (size_t i = 0; i < vdx.frameData.size(); ++i) {
                    rgb ^= hash(*vdx.frameData[i], i + 1);
                    indices ^= hash(*vdx.frameIndices[i], i + 1);
                    palettes ^= paletteHash(vdx.framePalettes[i]) + i;
                }
                if (std::getenv("VDX_CONTEXT_CASES") && !vdx.frameData.empty() && !vdx.frameIndices[0]->empty()) {
                    const auto &background = *vdx.frameData[0];
                    const auto &backgroundIndices = *vdx.frameIndices[0];
                    auto foreground = backgroundIndices;
                    for (size_t i = 0; i < foreground.size(); i += 7) foreground[i] = 0xff;
                    for (uint16_t flags : {uint16_t{2}, uint16_t{6}, uint16_t{32}, uint16_t{128}, uint16_t{160}}) {
                        auto contextual = parseVDXFileBorrowed(entry.filename, raw, mapping->first);
                        parseVDXChunks(contextual, VDXDecodeContext{background, backgroundIndices, foreground,
                            vdx.framePalettes[0], true}, flags);
                        for (size_t i = 0; i < contextual.frameData.size(); ++i) {
                            rgb ^= hash(*contextual.frameData[i], i + flags + 1);
                            indices ^= hash(*contextual.frameIndices[i], i + flags + 1);
                            palettes ^= paletteHash(contextual.framePalettes[i]) + i + flags;
                        }
                    }
                }
                frames += vdx.frameData.size();
                std::cout << vdx.width << 'x' << vdx.height << ' ' << vdx.frameData.size()
                    << ' ' << rgb << ' ' << indices << ' ' << palettes << ' ' << hash(vdx.audioData);
#ifndef VDX_BASELINE
                // Exercise asynchronous sequential decode against eager production
                // decode for every conventional still-first video in the corpus.
                auto source = parseVDXFileBorrowed(entry.filename, raw, mapping->first);
                auto first = std::ranges::find_if(source.chunks, [](const auto &c) {
                    return c.chunkType == 0x20 || c.chunkType == 0x25 || c.chunkType == 0;
                });
                if (first != source.chunks.end() && first->chunkType == 0x20) {
                    VDXStreamDecoder stream(source);
                    if (source.audioData != vdx.audioData) throw std::runtime_error("stream audio mismatch");
                    size_t i = 0;
                    while (stream.decodeNextFrame()) {
                        if (i >= vdx.frameData.size() || *source.frameData[0] != *vdx.frameData[i] || source.palette != vdx.framePalettes[i])
                            throw std::runtime_error("stream frame/palette mismatch at " + std::to_string(i));
                        ++i;
                    }
                    if (i != vdx.frameData.size()) throw std::runtime_error("stream frame count mismatch");
                    ++streamClips;
                }
#endif
            } catch (const std::exception &e) {
                ++errors;
                std::cout << " ERROR " << e.what();
            }
            std::cout << '\n';
        }
        if (limit && clips >= limit) break;
    }
    std::cerr << "clips=" << clips << " frames=" << frames << " stream-clips=" << streamClips
        << " errors=" << errors << " decode-seconds=" << decodeSeconds << " seconds="
        << std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count() << '\n';
    return errors ? 1 : 0;
}
