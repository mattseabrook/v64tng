#include "assets.h"
#include "basement.h"
#include <cstdlib>
#include "binary_file.h"
#include "console_log.h"
#include "bitmap.h"
#include "delta.h"
#include "grv_palette_fade.h"
#include "grv_runtime.h"
#include "lzss.h"
#include "vdx_stream.h"

#include <cassert>
#include <chrono>
#include <cstring>
#include <fstream>
#include <iostream>
#include <random>
#include <thread>

namespace {
std::expected<std::vector<uint8_t>, std::string> referenceLzss(
    std::span<const uint8_t> input, uint8_t mask, uint8_t bits, size_t maximum)
{
    if (!bits || bits > 8) return std::unexpected("Invalid LZSS length bit count");
    std::vector<uint8_t> out;
    size_t pos = 0;
    while (pos < input.size()) {
        unsigned flags = input[pos++];
        for (int bit = 0; bit < 8 && pos < input.size(); ++bit, flags >>= 1) {
            if (flags & 1) {
                if (out.size() == maximum) return std::unexpected("LZSS output exceeds safety limit");
                out.push_back(input[pos++]);
            } else {
                if (input.size() - pos < 2) return std::unexpected("Truncated LZSS back-reference");
                unsigned token = input[pos] | unsigned(input[pos + 1]) << 8;
                pos += 2;
                if (!token) return out;
                size_t length = (token & mask) + 3u;
                if (length > maximum - out.size()) return std::unexpected("LZSS output exceeds safety limit");
                size_t distance = token >> bits;
                if (!distance) distance = size_t{1} << (16 - bits);
                while (length--) out.push_back(distance <= out.size() ? out[out.size() - distance] : 0);
            }
        }
    }
    return std::unexpected("LZSS stream has no end marker");
}
void testLzss()
{
    std::mt19937 rng(0x564458);
    std::vector<uint8_t> scratch;
    for (int n = 0; n < 50000; ++n) {
        std::vector<uint8_t> bytes(rng() % 128);
        for (auto &b : bytes) b = static_cast<uint8_t>(rng());
        if (n % 2 == 0) bytes.insert(bytes.end(), {0, 0, 0});
        const auto bits = static_cast<uint8_t>(rng() % 11);
        const auto mask = static_cast<uint8_t>(rng());
        const size_t maximum = rng() % 4096;
        auto want = referenceLzss(bytes, mask, bits, maximum);
        auto got = lzssDecompressInto(bytes, mask, bits, scratch, maximum);
        assert(bool(want) == bool(got));
        if (want) assert(std::ranges::equal(*want, std::span{scratch}.first(*got)));
        else assert(want.error() == got.error());
    }
    // Explicit overlapping run, zero history crossing, zero-distance fallback,
    // missing terminator, truncated token and exact output-limit boundaries.
    for (const std::vector<uint8_t> bytes : {
        std::vector<uint8_t>{1, 'A', 0x1f, 0, 0, 0},
        std::vector<uint8_t>{0, 0x13, 0, 0, 0},
        std::vector<uint8_t>{0, 1, 0, 0, 0},
        std::vector<uint8_t>{0, 0}, std::vector<uint8_t>{1, 42}})
        for (size_t maximum = 0; maximum < 64; ++maximum) {
            auto want = referenceLzss(bytes, 15, 4, maximum);
            auto got = lzssDecompressChecked(bytes, 15, 4, maximum);
            assert(bool(want) == bool(got));
            if (want) assert(*want == *got); else assert(want.error() == got.error());
        }
    const auto capacity = scratch.capacity();
    auto result = lzssDecompressInto(std::array<uint8_t, 4>{1, 77, 0, 0}, 15, 4, scratch);
    assert(result && *result == 1 && scratch[0] == 77 && scratch.capacity() == capacity);
}
void word(std::vector<uint8_t> &bytes, uint16_t value)
{ bytes.push_back(static_cast<uint8_t>(value)); bytes.push_back(static_cast<uint8_t>(value >> 8)); }
void dword(std::vector<uint8_t> &bytes, uint32_t value)
{ word(bytes, static_cast<uint16_t>(value)); word(bytes, static_cast<uint16_t>(value >> 16)); }
std::vector<uint8_t> still(unsigned x = 2, unsigned y = 2)
{
    std::vector<uint8_t> data;
    word(data, static_cast<uint16_t>(x)); word(data, static_cast<uint16_t>(y)); word(data, 8);
    for (unsigned i = 0; i < 256; ++i) data.insert(data.end(), {uint8_t(i), uint8_t(255-i), uint8_t(i ^ 0x55)});
    for (unsigned i = 0; i < x*y; ++i) { data.push_back(uint8_t(i+1)); data.push_back(uint8_t(i+2)); word(data, uint16_t(i*6789)); }
    return data;
}
void testTiles()
{
    for (unsigned x = 1; x <= 16; ++x) for (unsigned y = 1; y <= 8; ++y) {
        auto data = still(x, y);
        std::array<RGBColor, 256> palette{}, other{};
        std::vector<uint8_t> rgb(x*y*16*3), indices(x*y*16), indicesOnly(indices.size());
        assert(getBitmapDataChecked(data, palette, rgb, indices));
        assert(getBitmapDataChecked(data, other, {}, indicesOnly));
        assert(indices == indicesOnly && palette == other);
        for (unsigned ty = 0; ty < y; ++ty) for (unsigned tx = 0; tx < x; ++tx) for (unsigned i = 0; i < 16; ++i) {
            const unsigned tile = ty*x+tx;
            const unsigned index = (uint16_t(tile*6789) & (0x8000u >> i)) ? uint8_t(tile+1) : uint8_t(tile+2);
            const size_t pixel = (ty*4+i/4)*x*4+tx*4+i%4;
            assert(indices[pixel] == index);
            assert(rgb[pixel*3] == palette[index].r && rgb[pixel*3+1] == palette[index].g && rgb[pixel*3+2] == palette[index].b);
        }
        data.pop_back();
        assert(!getBitmapDataChecked(data, palette, rgb, indices));
    }
    auto data = still();
    std::array<RGBColor, 256> palette{};
    std::vector<uint8_t> indices(64), rgb(192), mask(64), written(64);
    assert(getBitmapDataChecked(data, palette, rgb, indices));
    const auto original = indices;
    std::vector<uint8_t> delta{0, 0, 0x60};
    for (int i = 0; i < 16; ++i) delta.push_back(i % 2 ? 0xff : 7);
    mask[0] = 0xff; mask[1] = 9;
    assert(getDeltaBitmapDataChecked(delta, palette, {}, 8, indices, mask, written));
    assert(indices[0] == original[0] && !written[0] && indices[1] == 9 && written[1]);
    assert(indices[8] == 7 && indices[9] == 0 && indices[4] == original[4]);
    assert(!getDeltaBitmapDataChecked(delta, palette, {}, 8, {}, {}, {}));
    assert(!getDeltaBitmapDataChecked(delta, palette, std::span{rgb}.first(191), 8));
}
void chunk(std::vector<uint8_t> &file, uint8_t type, const std::vector<uint8_t> &payload)
{ file.push_back(type); file.push_back(0); dword(file, static_cast<uint32_t>(payload.size())); file.insert(file.end(), {0, 0}); file.insert(file.end(), payload.begin(), payload.end()); }
std::vector<uint8_t> movie(bool malformed = false)
{
    std::vector<uint8_t> bytes{0x67, 0x92, 0, 0, 0, 0, 15, 0};
    chunk(bytes, 0x20, still());
    for (int i = 0; i < 40; ++i) chunk(bytes, 0x00, {});
    chunk(bytes, 0x80, {1, 2, 3, 4});
    chunk(bytes, 0x25, malformed ? std::vector<uint8_t>{1} : std::vector<uint8_t>{0, 0, 0x6c, 17});
    // Palette update must recolor untouched pixels as well as the changed tile.
    std::vector<uint8_t> paletteDelta{35, 0};
    paletteDelta.resize(34, 0); paletteDelta[3] = 0x80;
    paletteDelta.insert(paletteDelta.end(), {19, 21, 23});
    chunk(bytes, 0x25, paletteDelta);
    return bytes;
}
void testStream()
{
    auto bytes = movie();
    auto eager = parseVDXFile("test", bytes);
    parseVDXChunks(eager);
    auto sequential = parseVDXFile("test", bytes);
    {
        VDXStreamDecoder stream(sequential);
        assert(stream.totalFrames == eager.frameData.size());
        assert(sequential.audioData == eager.audioData);
        size_t frames = 0;
        while (stream.decodeNextFrame()) {
            assert(*sequential.frameData[0] == *eager.frameData[frames]);
            assert(sequential.palette == eager.framePalettes[frames]);
            ++frames;
            if (frames % 7 == 0) std::this_thread::yield();
        }
        assert(frames == eager.frameData.size());
    }
    for (int i = 0; i < 100; ++i) {
        auto source = parseVDXFile("cancel", bytes);
        VDXStreamDecoder stream(source);
        if (i % 2) assert(stream.decodeNextFrame());
        // Destructor must wake and join a producer blocked on a full queue.
        if (i % 10 == 0) std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    auto broken = parseVDXFile("broken", movie(true));
    VDXStreamDecoder stream(broken);
    bool threw = false;
    size_t frames = 0;
    try { while (stream.decodeNextFrame()) ++frames; }
    catch (const std::runtime_error &) { threw = true; }
    assert(threw && frames == 41);
}
void testFade()
{
    for (size_t size = 0; size < 800; ++size) {
        std::vector<uint8_t> source(size), out(size);
        for (size_t i = 0; i < size; ++i) source[i] = static_cast<uint8_t>(i);
        for (bool in : {false, true}) for (unsigned tick = 0; tick < 20; ++tick) {
            scaleGrvPaletteFade(source, out, in, tick);
            const auto gains = grvPaletteFadeGains(in, tick);
            for (size_t i = 0; i < size; ++i) assert(out[i] == source[i]*gains[i%3]/256);
            auto alias = source;
            scaleGrvPaletteFade(alias, alias, in, tick);
            assert(alias == out);
        }
    }
}
void writeFile(const std::filesystem::path &path, std::span<const uint8_t> bytes)
{ std::ofstream file(path, std::ios::binary); file.write(reinterpret_cast<const char *>(bytes.data()), static_cast<std::streamsize>(bytes.size())); }
void testInputCache(const std::filesystem::path &root)
{
    // Persistent top-edge changes must invalidate a cached target even when
    // the input-loop address is unchanged. Runtime copies retain independent
    // persistent records; cached views must never point back to the original.
    std::vector<uint8_t> script{0x2c, 35, 0, 4, 0x0b, 0x0c, 'A', 10, 0, 0x13,
        0x2c, 37, 0, 5, 0x15, 4, 0};
    writeFile(root / "test.grv", script);
    auto loaded = GrvRuntime::load(root / "test.grv", root);
    assert(loaded);
    auto &runtime = *loaded;
    assert(runtime.boot());
    for (int i = 0; i < 20; ++i) assert(runtime.topBarTarget() == 35);
    auto copy = runtime;
    auto changed = copy.handleKey('A');
    assert(changed && *changed);
    assert(copy.topBarTarget() == 37 && runtime.topBarTarget() == 35);
    assert(runtime.handleKey('Z'));
    // Branch resolution depends on variables, even at the same loop address.
    script = {0x15, 3, 0, 0x0b, 0x9a, 0, 0xb0, 26, 0,
        0x0d, 0, 0, 0, 0, 0x7f, 2, 79, 0, 35, 0, 4,
        0x0c, 'A', 43, 0, 0x13,
        0x0d, 0, 0, 0, 0, 0x7f, 2, 79, 0, 37, 0, 5,
        0x0c, 'A', 43, 0, 0x13,
        0x9f, 0, 0x15, 3, 0};
    writeFile(root / "branch.grv", script);
    for (auto convention : {GrvHotspotConvention::Dos, GrvHotspotConvention::Windows}) {
        auto branch = GrvRuntime::load(root / "branch.grv", root,
            GrvSaveConvention::Auto, CellPuzzle::Flavor::Dos, convention);
        assert(branch && branch->boot());
        assert(branch->topBarTarget() == 35);
        assert(branch->handleKey('A'));
        assert(branch->variables()[0] == 1 && branch->topBarTarget() == 37);
    }
    // Resource resolution must use the immutable load-time snapshot, including
    // exact native 12-byte names, after the RL file is removed.
    std::vector<uint8_t> rl(20, 0);
    std::memcpy(rl.data(), "clip.vdx", 8);
    writeFile(root / "at.rl", rl);
    auto resources = GrvRuntime::load(root / "test.grv", root);
    assert(resources);
    std::filesystem::remove(root / "at.rl");
    assert(resources->resolve(0) && resources->resolve(0)->name() == "clip.vdx");
    assert(!resources->resolve(1) && !resources->resolve(0xfc00));
    std::vector<std::thread> readers;
    for (int i = 0; i < 4; ++i) readers.emplace_back([&] {
        for (int j = 0; j < 1000; ++j) assert(resources->resolve(0)->name() == "clip.vdx");
    });
    for (auto &reader : readers) reader.join();
}
void testHotspotGeometry(const std::filesystem::path &root)
{
    for (uint8_t op : {uint8_t{0x0d}, uint8_t{0x3b}, uint8_t{0x53}}) {
        std::vector<uint8_t> script{0x15, 3, 0, 0x0b, op};
        if (op == 0x3b) script.push_back(1);
        word(script, 100); word(script, 100); word(script, 200); word(script, 200);
        word(script, 3);
        if (op != 0x53) script.push_back(5);
        script.push_back(0x13);
        writeFile(root / "rect.grv", script);
        for (auto convention : {GrvHotspotConvention::Dos, GrvHotspotConvention::Windows}) {
            auto runtime = GrvRuntime::load(root / "rect.grv", root,
                GrvSaveConvention::Auto, CellPuzzle::Flavor::Dos, convention);
            assert(runtime && runtime->boot());
            const auto view = runtime->hotspotAt(op == 0x53 ? 0 : 150,
                op == 0x53 ? 0 : 70, 640, 320);
            assert(view);
            for (uint16_t x : {99, 100, 101, 199, 200, 201})
                for (uint16_t y : {99, 100, 101, 199, 200, 201}) {
                    const bool inside = x >= 100 && x <= 200 && y >= 100 && y <= 200;
                    assert(view->contains(x, y) == (op == 0x53 ? !inside : inside));
                }
        }
    }
    bool evaluated = false;
    consoleLogLazy("GRV_TRACE", [&] { evaluated = true; return std::string{"unused"}; });
    assert(!evaluated);
}
void testDungeonExit()
{
    // A single wall separates the two ends. The spawn side must never win.
    std::vector<std::pair<int,int>> queue;
    std::array<std::array<int, MAP_COLS>, MAP_ROWS> distance{};
    for (int y = 0; y < MAP_ROWS; ++y)
        for (int x = 0; x < MAP_COLS; ++x)
            if (basementMap[y][x] == 0xf0) {
                queue.emplace_back(x, y);
                distance[y][x] = 1;
            }
    assert(queue.size() == 1);
    int exits = 0;
    for (size_t i = 0; i < queue.size(); ++i) {
        const auto [x,y] = queue[i];
        if (atCryptExit(x + 0.5f, y + 0.5f)) {
            assert(distance[y][x] > 300);
            assert(basementMap[y][x-1] == cryptArchFirst + y - cryptWallY);
            assert(!atCryptExit(x - 1.5f, y + 0.5f));
            ++exits;
        }
        for (auto [nx,ny] : {std::pair{x-1,y}, {x+1,y}, {x,y-1}, {x,y+1}}) {
            if (nx < 0 || nx >= MAP_COLS || ny < 0 || ny >= MAP_ROWS ||
                basementMap[ny][nx] || distance[ny][nx]) continue;
            distance[ny][nx] = distance[y][x] + 1;
            queue.emplace_back(nx, ny);
        }
    }
    assert(exits == 3);
}

// Optional retail integration. Only the temporary directory receives saves.
void testRetailDungeon(const std::filesystem::path &root, const std::filesystem::path &source)
{
    const auto dir = root / "dungeon";
    std::filesystem::create_directory(dir);
    // GETCD checks for both discs when returning from the game menu.
    for (auto marker : {"B.GJD", "AT.GJD"}) std::ofstream{dir / marker};
    for (auto name : {"SCRIPT.GRV", "GRATE.GRV", "MAZE.GRV", "CR.GRV"})
        std::filesystem::copy_file(source / name, dir / name);
    for (auto mode : {GrvHotspotConvention::Dos, GrvHotspotConvention::Windows}) {
        auto vm = GrvRuntime::load(dir / "SCRIPT.GRV", dir, GrvSaveConvention::Auto,
            CellPuzzle::Flavor::Dos, mode).value();
        assert(vm.follow(0x1700) && !vm.resumeSolvedMaze());
        assert(vm.solvePuzzle() && vm.activeLoop() == 0x44);
        auto checkExit = [](GrvRuntime maze) {
            assert(maze.mazeCryptExit() == 0x04cc);
            auto result = maze.follow(*maze.mazeCryptExit());
            assert(result && !result->ended && maze.activeLoop() == 0x159);
            assert(maze.variables()[0x8d] == 6 && maze.variables()[0xf4] != 49);
            assert(!maze.mazeCryptExit());
        };
        checkExit(vm);
        auto original = vm;
        auto forward = original.activateAt(320, 160, 640, 320);
        assert(forward && original.follow(*forward) && original.activeLoop() != 0x44);
        assert(vm.follow(vm.topBarTarget().value()) && vm.activeLoop() == 0x17d4);
        auto menu = vm;
        assert(vm.follow(0x1c55) && vm.resumeSolvedMaze());
        checkExit(vm);
        assert(menu.follow(0x2156) && menu.follow(0x0287) && menu.resumeSolvedMaze());
        checkExit(menu);
    }
}

void testFiles(const std::filesystem::path &root)
{
    writeFile(root / "MiXeD.DAT", std::array<uint8_t, 3>{1, 2, 3});
    setAssetRoot(root);
    assert(assetPath("mixed.dat") == root / "MiXeD.DAT");
    assert(readBinaryFile(assetPath("MIXED.DAT")) == (std::vector<uint8_t>{1, 2, 3}));
    bool rejected = false;
    try { (void)readBinaryFile(assetPath("mixed.dat"), 2); }
    catch (const std::runtime_error &) { rejected = true; }
    assert(rejected);
    auto next = root / "next";
    std::filesystem::create_directory(next);
    writeFile(next / "new.dat", std::array<uint8_t, 1>{9});
    setAssetRoot(next);
    assert(assetPath("NEW.DAT") == next / "new.dat");
}
}
int main(int argc, char **argv)
{
    assert(argc == 2);
    const auto root = std::filesystem::absolute(argv[1]);
    std::filesystem::create_directories(root);
    testLzss(); std::cout << "LZSS: 50,000 differential streams and boundary cases passed\n";
    testTiles(); std::cout << "Tiles: geometry, RGB/index agreement, matte and truncation checks passed\n";
    testStream(); std::cout << "Streaming: ordered eager parity, cancellation, full queue and worker errors passed\n";
    testFade(); std::cout << "Fades: rounding and in-place parity passed\n";
    testInputCache(root); std::cout << "VM: cache invalidation, copied runtime and concurrent resource reads passed\n";
    testHotspotGeometry(root); std::cout << "Hotspots: inclusive and inverted boundaries passed for both conventions; lazy logging gate passed\n";
    testDungeonExit(); std::cout << "Dungeon: crypt reachable only on the far side of the entrance wall\n";
    if (const char *assets = std::getenv("T7G_TEST_ASSETS")) {
        testRetailDungeon(root, assets);
        std::cout << "Dungeon: original navigation, crypt, resume and reload passed\n";
    }
    testFiles(root); std::cout << "Files: case index, root invalidation and bounded reads passed\n";
}
