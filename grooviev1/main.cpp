#ifdef _WIN32
#include "tools.h"
#include <windows.h>
#else
#include <sys/wait.h>
#endif

#include <algorithm>
#include <array>
#include <cctype>
#include <charconv>
#include <cstdlib>
#include <random>
#include "../include/xmi2mid.hpp"
#include <cstdio>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iomanip>
#include <limits>
#include <numeric>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <sstream>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

#include "../include/grv.h"
#include "../include/delta.h"
#include "../include/lzss.h"
#include "../include/rl.h"
#include "cli_options.h"

namespace fs = std::filesystem;

using RGB = RGBColor;

enum class ImageSizing { Resize, Fit, Fill };

struct Options
{
    std::vector<std::string> framePaths;
    std::string inputDir;
    std::string outputPath;
    std::string wavPath;
    int width = 0;
    int height = 0;
    int resizeWidth = 0;
    int resizeHeight = 0;
    int fps = 15;
    int lowerIntermediateQuality = -1;
    size_t audioChunkBytes = 2048;
    size_t holdFrames = 0;
    int maxLocalPaletteUpdates = 32;
    bool rawInput = false;
    ImageSizing sizing = ImageSizing::Resize;
    bool stablePalette = false;
    bool compress = false;
    bool validate = true;
    uint8_t lengthMask = 0x7F;
    uint8_t lengthBits = 7;
};

struct Block
{
    uint8_t type = 0;
    std::vector<uint8_t> data;
};

struct EncodeStats
{
    size_t opMap = 0;
    size_t op60 = 0;
    size_t op61 = 0;
    size_t opSkip = 0;
    size_t opSolidRun = 0;
    size_t opSolidSeq = 0;
    size_t opGeneric = 0;
    size_t localPaletteUpdates = 0;
};

static constexpr int kGroovieWidth = 640;
static constexpr int kGroovieMaxHeight = 480;
// DOS reads the payload and, when it fits, the next eight-byte header in
// one 16-bit read. Keep that combined count representable too.
static constexpr size_t kDosDeltaBudget = UINT16_MAX - 8;

static bool isValidGroovieGeometry(int width, int height)
{
    return width == kGroovieWidth && height > 0 && height <= kGroovieMaxHeight &&
           (height % 4) == 0;
}

static void printUsage()
{
    std::cout
        << "grooviev1 - VDX, RL/GJD, FNT and GRV tools\n\n"
        << "Help: -h, --h, -help, --help (show the command overview; exits successfully)\n\n"
#ifdef _WIN32
        << "Without arguments, opens the Asset Browser and GRV Editor tools.\n\n"
#endif
        << "Commands:\n"
        << "  grv-disassemble INPUT.grv OUTPUT.asm [--resources DIR] [--hotspots dos|windows] [--raw]\n"
        << "  grv-assemble INPUT.asm OUTPUT.grv  Rebuild the listing's hex byte column\n"
        << "  encode         Encode image sequence to VDX (default when no subcommand is given)\n"
        << "  extract-indexed INPUT.vdx OUT_DIR   Export lossless IDX/PAL frames\n"
        << "  encode-indexed INPUT_DIR OUTPUT.vdx Encode lossless indexed sequence\n"
        << "  archive-pack   Pack loose files into .GJD and generate matching .RL\n"
        << "  archive-list   List entries from an .RL/.GJD pair\n"
        << "  archive-unpack Extract entries from an .RL/.GJD pair\n\n"
        << "  fnt-list       Inspect SPHINX.FNT layout and glyph metadata\n"
        << "  fnt-from-ttf INPUT.ttf OUTPUT.fnt [--palette-vdx SCENE.vdx] [--characters TEXT] [--pixel-scale N]\n"
        << "  fnt-extract    Export SPHINX.FNT glyph bitmaps + metadata files\n"
        << "  fnt-pack       Rebuild SPHINX.FNT from extracted glyph bitmaps\n\n"
        << "  cursor ROB.GJD                            Export cursor PNG sequences\n"
        << "  gjd FILE.RL                               Extract VDX files from matching GJD\n"
        << "  rl FILE.RL                                List records without a GJD\n"
        << "  vdx FILE.VDX|FILE.GJD                     Inspect headers and chunks\n"
        << "  png FILE.VDX [raw|video]                  Export frames and WAV, optionally preview MKV\n"
        << "  xmi SONG [extract|play [N] | list | all]   Convert or preview XMI.GJD sequences\n\n"
        << "Usage:\n"
        << "  grooviev1.exe --output out.vdx [options] frame1 frame2 ...\n"
        << "  grooviev1.exe --output out.vdx --input-dir frames [options]\n\n"
        << "Options:\n"
        << "  --output PATH                      Output VDX file (required)\n"
        << "  --input-dir DIR                    Read frames from DIR (sorted by name)\n"
        << "  --raw                              Treat frames as raw RGB24 files\n"
        << "  --width N                          Required for --raw; must be 640\n"
        << "  --height N                         Required for --raw; max 480, divisible by 4\n"
        << "  --resize WxH                       Nearest-neighbour resize; width 640, height 4..480 / 4\n"
        << "  --fit WxH                          Fit images into a black canvas of the given size\n"
        << "  --fill WxH                         Fill the canvas with an aspect-preserving center crop\n"
        << "  --stable-palette                   Use one scene palette and stabilize small pixel changes\n"
        << "  --dos-canonical                    Alias for --resize 640x320\n"
        << "  --fps N                            VDX header frame rate, 1..65535 (default: 15)\n"
        << "  --wav PATH                         Optional WAV audio for 0x80 interleave\n"
        << "  --audio-chunk-bytes N              Maximum PCM bytes/chunk before compression; default 2048\n"
        << "  --hold-frames N                    Append 0..65535 timed 0x00 no-change chunks\n"
        << "  --lower-intermediate-quality 0..9  Quantize frames 1..N-1; 0 lowest, 9 highest\n"
        << "  --max-local-palette-updates N      0..256 per 0x25 palette edits (default: 32)\n"
        << "  --compress                         Enable native-compatible VDX LZSS compression (off by default)\n"
        << "  --no-compress                      Explicitly write raw chunks (the default)\n"
        << "  --length-mask N                    Must equal (1 << length-bits) - 1 (default: 127)\n"
        << "  --length-bits N                    LZSS length bits, 1..8 (default: 7)\n"
        << "  --no-validate                      Skip internal round-trip validation\n\n"
        << "Image inputs require ImageMagick's magick on PATH. --raw accepts RGB24 directly.\n"
        << "RGB encoding quantizes colours and can simplify still tiles; use indexed commands for lossless editing.\n"
        << "--input-dir cannot be combined with explicit frames; --raw discovers only .raw files.\n\n"
        << "Archive usage:\n"
        << "  grooviev1.exe archive-pack --rl ROOM.RL --gjd ROOM.GJD [--input-dir DIR] [files...]\n"
        << "  grooviev1.exe archive-pack --rl ROOM.RL --gjd ROOM.GJD --manifest DIR/_archive-order.txt\n"
        << "  grooviev1.exe archive-list --rl ROOM.RL [--gjd ROOM.GJD]\n"
        << "  grooviev1.exe archive-unpack --rl ROOM.RL --out-dir DIR [--gjd ROOM.GJD]\n\n"
        << "  archive-list/unpack: --macbinary reads the archive's MacBinary data fork\n"
        << "  archive-pack/unpack: --mac-t7gdata retains FF separators outside RL lengths\n"
        << "  Mac T7GM resources: python3 grooviev1/mac_resources.py --help\n\n"
        << "Archive defaults: matching .GJD beside .RL; unpack requires a new output directory.\n"
        << "Packing uses manifest order when supplied/found, otherwise explicit order then sorted directory files.\n"
        << "Indexed commands preserve pixel indices, all 256 palette entries and PCM chunk positions.\n"
        << "Indexed encoding requires first-frame 4x4 tiles to use at most two palette indices.\n"
        << "Indexed output directories/files and GRV output files must not exist.\n"
        << "RGB encoding, font export/packing and archive packing may overwrite output files.\n"
        << "GRV assembly uses the hex byte column; mnemonic edits do not rewrite bytes.\n\n"
        << "FNT usage:\n"
        << "  grooviev1.exe fnt-list --fnt SPHINX.FNT\n"
        << "  grooviev1.exe fnt-extract --fnt SPHINX.FNT --out-dir ./sphinx_font\n"
        << "  grooviev1.exe fnt-pack --input-dir ./sphinx_font --output SPHINX_NEW.FNT [--charmap ./sphinx_font/charmap.bin] [--glyphs ./sphinx_font/glyphs.csv]\n";
    std::cout << "\nEvery option accepts single/double dashes and short/full names:\n";
    std::cout << "  -h, --h, -help, --help\n";
    for (const auto &option : cli::groovieOptions)
        std::cout << "  -" << option.shortName << ", --" << option.shortName
                  << ", -" << option.longName << ", --" << option.longName
                  << (option.takesValue ? " VALUE\n" : "\n");
    std::cout << "\nBare subcommands are retained; these prefixed aliases also work:\n";
    for (const auto &command : cli::groovieCommands)
        std::cout << "  " << command.longName << ": -" << command.shortName
                  << ", --" << command.shortName << ", -" << command.longName
                  << ", --" << command.longName << '\n';
}

static bool parseInt(const std::string &s, int &out)
{
    try
    {
        size_t idx = 0;
        const int v = std::stoi(s, &idx, 0);
        if (idx != s.size())
            return false;
        out = v;
        return true;
    }
    catch (...)
    {
        return false;
    }
}

static bool parseSizeT(const std::string &s, size_t &out)
{
    if (s.empty() || s.front() == '-')
        return false;
    try
    {
        size_t idx = 0;
        const unsigned long long v = std::stoull(s, &idx, 0);
        if (idx != s.size() || v > std::numeric_limits<size_t>::max())
            return false;
        out = static_cast<size_t>(v);
        return true;
    }
    catch (...)
    {
        return false;
    }
}

static bool parseSizeSpec(const std::string &s, int &w, int &h)
{
    const size_t x = s.find_first_of("xX");
    if (x == std::string::npos)
        return false;
    int pw = 0;
    int ph = 0;
    if (!parseInt(s.substr(0, x), pw) || !parseInt(s.substr(x + 1), ph))
        return false;
    if (pw <= 0 || ph <= 0)
        return false;
    w = pw;
    h = ph;
    return true;
}

static bool parseOptions(int argc, char **argv, Options &opt)
{
    for (int i = 1; i < argc; ++i)
    {
        const std::string arg = argv[i];
        auto needValue = [&](const char *name) -> const char * {
            if (i + 1 >= argc)
            {
                std::cerr << "Missing value for " << name << "\n";
                return nullptr;
            }
            return argv[++i];
        };

        if (arg == "--output")
        {
            const char *v = needValue("--output");
            if (!v)
                return false;
            opt.outputPath = v;
        }
        else if (arg == "--input-dir")
        {
            const char *v = needValue("--input-dir");
            if (!v)
                return false;
            opt.inputDir = v;
        }
        else if (arg == "--wav")
        {
            const char *v = needValue("--wav");
            if (!v)
                return false;
            opt.wavPath = v;
        }
        else if (arg == "--width")
        {
            const char *v = needValue("--width");
            if (!v || !parseInt(v, opt.width))
                return false;
        }
        else if (arg == "--height")
        {
            const char *v = needValue("--height");
            if (!v || !parseInt(v, opt.height))
                return false;
        }
        else if (arg == "--resize" || arg == "--fit" || arg == "--fill")
        {
            const char *v = needValue(arg.c_str());
            if (!v || !parseSizeSpec(v, opt.resizeWidth, opt.resizeHeight))
                return false;
            if (arg == "--fill") opt.sizing = ImageSizing::Fill;
            else if (arg == "--fit") opt.sizing = ImageSizing::Fit;
            else opt.sizing = ImageSizing::Resize;
        }
        else if (arg == "--dos-canonical")
        {
            opt.resizeWidth = 640;
            opt.resizeHeight = 320;
            opt.sizing = ImageSizing::Resize;
        }
        else if (arg == "--stable-palette")
            opt.stablePalette = true;
        else if (arg == "--fps")
        {
            const char *v = needValue("--fps");
            if (!v || !parseInt(v, opt.fps))
                return false;
        }
        else if (arg == "--lower-intermediate-quality")
        {
            const char *v = needValue("--lower-intermediate-quality");
            if (!v || !parseInt(v, opt.lowerIntermediateQuality))
                return false;
        }
        else if (arg == "--max-local-palette-updates")
        {
            const char *v = needValue("--max-local-palette-updates");
            if (!v || !parseInt(v, opt.maxLocalPaletteUpdates))
                return false;
        }
        else if (arg == "--audio-chunk-bytes")
        {
            const char *v = needValue("--audio-chunk-bytes");
            if (!v || !parseSizeT(v, opt.audioChunkBytes))
                return false;
        }
        else if (arg == "--hold-frames")
        {
            const char *v = needValue("--hold-frames");
            if (!v || !parseSizeT(v, opt.holdFrames))
                return false;
        }
        else if (arg == "--length-mask")
        {
            int v = 0;
            const char *s = needValue("--length-mask");
            if (!s || !parseInt(s, v) || v < 0 || v > 255)
                return false;
            opt.lengthMask = static_cast<uint8_t>(v);
        }
        else if (arg == "--length-bits")
        {
            int v = 0;
            const char *s = needValue("--length-bits");
            if (!s || !parseInt(s, v) || v <= 0 || v > 8)
                return false;
            opt.lengthBits = static_cast<uint8_t>(v);
        }
        else if (arg == "--raw")
        {
            opt.rawInput = true;
        }
        else if (arg == "--compress")
        {
            opt.compress = true;
        }
        else if (arg == "--no-compress")
        {
            opt.compress = false;
        }
        else if (arg == "--no-validate")
        {
            opt.validate = false;
        }
        else if (arg.starts_with("-"))
        {
            std::cerr << "Unknown encode option: " << arg << "\n";
            return false;
        }
        else
        {
            opt.framePaths.push_back(arg);
        }
    }

    if (opt.outputPath.empty())
    {
        std::cerr << "--output is required\n";
        return false;
    }
    if (opt.fps < 1 || opt.fps > 65535)
    {
        std::cerr << "--fps must be in [1, 65535]\n";
        return false;
    }
    if (opt.lowerIntermediateQuality != -1 && (opt.lowerIntermediateQuality < 0 || opt.lowerIntermediateQuality > 9))
    {
        std::cerr << "--lower-intermediate-quality must be in [0, 9]\n";
        return false;
    }
    if (opt.maxLocalPaletteUpdates < 0 || opt.maxLocalPaletteUpdates > 256)
    {
        std::cerr << "--max-local-palette-updates must be in [0, 256]\n";
        return false;
    }
    if (opt.audioChunkBytes == 0)
    {
        std::cerr << "--audio-chunk-bytes must be > 0\n";
        return false;
    }
    if (opt.holdFrames > 65535)
    {
        std::cerr << "--hold-frames must be in [0, 65535]\n";
        return false;
    }
    if (opt.lengthMask != static_cast<uint8_t>((1u << opt.lengthBits) - 1u))
    {
        std::cerr << "--length-mask must equal (1 << --length-bits) - 1 for native-compatible output\n";
        return false;
    }

    if (!opt.inputDir.empty() && !opt.framePaths.empty())
    {
        std::cerr << "--input-dir cannot be combined with explicit frames\n";
        return false;
    }
    if (!opt.inputDir.empty())
    {
        std::vector<std::string> discovered;
        const std::array<std::string, 9> exts = {
            ".png", ".bmp", ".jpg", ".jpeg", ".tif", ".tiff", ".gif", ".webp", ".raw"};

        for (const auto &entry : fs::directory_iterator(opt.inputDir))
        {
            if (!entry.is_regular_file())
                continue;
            const std::string ext = entry.path().extension().string();
            std::string lower = ext;
            std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            if (opt.rawInput ? lower == ".raw" : (lower != ".raw" && std::find(exts.begin(), exts.end(), lower) != exts.end()))
                discovered.push_back(entry.path().string());
        }
        std::sort(discovered.begin(), discovered.end());
        opt.framePaths = std::move(discovered);
    }

    if (opt.framePaths.empty())
    {
        std::cerr << "No input frames provided\n";
        return false;
    }

    if (opt.rawInput && !isValidGroovieGeometry(opt.width, opt.height))
    {
        std::cerr << "RAW mode requires --width 640 and --height in [4, 480], divisible by 4\n";
        return false;
    }
    if (opt.rawInput && opt.sizing != ImageSizing::Resize)
    {
        std::cerr << "--fit and --fill require image inputs\n";
        return false;
    }

    if ((opt.resizeWidth != 0 || opt.resizeHeight != 0) &&
        !isValidGroovieGeometry(opt.resizeWidth, opt.resizeHeight))
    {
        std::cerr << "Resize output must be 640 pixels wide and 4..480 pixels high, divisible by 4\n";
        return false;
    }

    return true;
}

#ifdef _WIN32
static std::vector<uint8_t> readMagick(const std::string &command, const fs::path &path)
{
    using Handle = std::unique_ptr<void, decltype(&CloseHandle)>;
    SECURITY_ATTRIBUTES attributes{sizeof(SECURITY_ATTRIBUTES), nullptr, TRUE};
    HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, &attributes,
                              OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE)
        throw std::runtime_error("Cannot open image: " + path.string());
    Handle input(file, CloseHandle);
    HANDLE readEnd = nullptr;
    HANDLE writeEnd = nullptr;
    if (!CreatePipe(&readEnd, &writeEnd, &attributes, 0))
        throw std::runtime_error("Cannot create ImageMagick output pipe");
    Handle output(readEnd, CloseHandle);
    Handle childOutput(writeEnd, CloseHandle);
    if (!SetHandleInformation(readEnd, HANDLE_FLAG_INHERIT, 0))
        throw std::runtime_error("Cannot configure ImageMagick output pipe");

    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    startup.dwFlags = STARTF_USESTDHANDLES;
    startup.hStdInput = file;
    startup.hStdOutput = writeEnd;
    startup.hStdError = GetStdHandle(STD_ERROR_HANDLE);
    PROCESS_INFORMATION process{};
    std::wstring commandLine = fs::path(command).wstring();
    if (!CreateProcessW(nullptr, commandLine.data(), nullptr, nullptr, TRUE, 0, nullptr,
                        nullptr, &startup, &process))
    {
        if (GetLastError() == ERROR_FILE_NOT_FOUND)
            throw std::runtime_error("Install ImageMagick and put magick on PATH");
        throw std::runtime_error("Cannot start ImageMagick for: " + path.string());
    }
    Handle child(process.hProcess, CloseHandle);
    CloseHandle(process.hThread);
    childOutput.reset();

    std::vector<uint8_t> data;
    std::array<uint8_t, 16384> buffer;
    DWORD count = 0;
    while (ReadFile(readEnd, buffer.data(), static_cast<DWORD>(buffer.size()), &count, nullptr) && count)
        data.insert(data.end(), buffer.begin(), buffer.begin() + count);

    DWORD exitCode = 0;
    if (WaitForSingleObject(child.get(), INFINITE) != WAIT_OBJECT_0 ||
        !GetExitCodeProcess(child.get(), &exitCode) || exitCode != 0)
        throw std::runtime_error("ImageMagick could not decode: " + path.string());
    return data;
}
#else
static std::vector<uint8_t> readMagick(const std::string &command, const fs::path &path)
{
    // Only the input path varies with user data. Quote it as one shell word.
    std::string invocation = command + " < '";
    for (char c : path.native())
        invocation += c == '\'' ? "'\\''" : std::string(1, c);
    invocation += '\'';

    std::unique_ptr<FILE, decltype(&pclose)> pipe(popen(invocation.c_str(), "r"), pclose);
    if (!pipe)
        throw std::runtime_error("Cannot start ImageMagick for: " + path.string());

    std::vector<uint8_t> data;
    std::array<uint8_t, 16384> buffer;
    while (size_t count = std::fread(buffer.data(), 1, buffer.size(), pipe.get()))
        data.insert(data.end(), buffer.begin(), buffer.begin() + count);
    const bool readFailed = std::ferror(pipe.get());
    const int status = pclose(pipe.release());
    if (status != -1 && WIFEXITED(status) && WEXITSTATUS(status) == 127)
        throw std::runtime_error("Install ImageMagick and put magick on PATH");
    if (readFailed || status != 0)
        throw std::runtime_error("ImageMagick could not decode: " + path.string());
    return data;
}
#endif

static std::vector<uint8_t> loadImageMagickRGB24(const std::string &path, const Options &opt,
                                                 int &width, int &height)
{
    // The first scene of each input file is one VDX frame.
    std::string command = "magick \"-[0]\" -colorspace sRGB -background black -alpha remove -alpha off";
    if (opt.sizing != ImageSizing::Resize)
    {
        const auto geometry = std::to_string(opt.resizeWidth) + "x" + std::to_string(opt.resizeHeight);
        command += " -filter Lanczos -resize " + geometry;
        if (opt.sizing == ImageSizing::Fill) command += "^";
        command += " +repage -gravity center -extent " + geometry;
    }
    command += " -type TrueColor -depth 8 ppm:-";
    const auto ppm = readMagick(command, fs::path(path));

    size_t cursor = 0;
    auto token = [&]() -> std::string_view {
        while (cursor < ppm.size())
        {
            if (std::isspace(ppm[cursor]))
                ++cursor;
            else if (ppm[cursor] == '#')
                while (cursor < ppm.size() && ppm[cursor] != '\n')
                    ++cursor;
            else
                break;
        }
        const size_t start = cursor;
        while (cursor < ppm.size() && !std::isspace(ppm[cursor]) && ppm[cursor] != '#')
            ++cursor;
        if (cursor == start)
            return {};
        return {reinterpret_cast<const char *>(ppm.data() + start), cursor - start};
    };
    auto dimension = [&]() -> int {
        const auto value = token();
        if (value.empty())
            return 0;
        int parsed = 0;
        const auto [end, error] = std::from_chars(value.data(), value.data() + value.size(), parsed);
        return error == std::errc{} && end == value.data() + value.size() ? parsed : 0;
    };

    const auto format = token();
    width = dimension();
    height = dimension();
    if (format != "P6" || width <= 0 || height <= 0 || token() != "255" ||
        cursor == ppm.size() || !std::isspace(ppm[cursor]))
        throw std::runtime_error("Invalid RGB image from ImageMagick: " + path);

    // Consume only the header separator. Pixel bytes may also be whitespace.
    ++cursor;
    const size_t rgbBytes = ppm.size() - cursor;
    if (static_cast<uint64_t>(width) * height * 3 != rgbBytes ||
        (opt.sizing != ImageSizing::Resize && (width != opt.resizeWidth || height != opt.resizeHeight)))
        throw std::runtime_error("Unexpected RGB image size from ImageMagick: " + path);
    return {ppm.begin() + static_cast<std::ptrdiff_t>(cursor), ppm.end()};
}

static std::vector<uint8_t> resizeNearestRGB(const std::vector<uint8_t> &src, int sw, int sh, int dw, int dh)
{
    if (sw == dw && sh == dh)
        return src;

    std::vector<uint8_t> out(static_cast<size_t>(dw) * static_cast<size_t>(dh) * 3);
    for (int y = 0; y < dh; ++y)
    {
        const int sy = (y * sh) / dh;
        for (int x = 0; x < dw; ++x)
        {
            const int sx = (x * sw) / dw;
            const size_t s = (static_cast<size_t>(sy) * static_cast<size_t>(sw) + static_cast<size_t>(sx)) * 3;
            const size_t d = (static_cast<size_t>(y) * static_cast<size_t>(dw) + static_cast<size_t>(x)) * 3;
            out[d + 0] = src[s + 0];
            out[d + 1] = src[s + 1];
            out[d + 2] = src[s + 2];
        }
    }
    return out;
}

static std::vector<uint8_t> loadRawRGB24(const std::string &path, int width, int height)
{
    const size_t expected = static_cast<size_t>(width) * static_cast<size_t>(height) * 3;
    std::ifstream in(path, std::ios::binary);
    if (!in)
        throw std::runtime_error("Failed to open RAW frame: " + path);
    in.seekg(0, std::ios::end);
    const size_t size = static_cast<size_t>(in.tellg());
    in.seekg(0, std::ios::beg);
    if (size != expected)
        throw std::runtime_error("RAW size mismatch for frame: " + path);

    std::vector<uint8_t> data(size);
    in.read(reinterpret_cast<char *>(data.data()), static_cast<std::streamsize>(size));
    return data;
}

static uint8_t quantizeChannel(uint8_t v, int quality)
{
    const int bits = std::max(1, 1 + (quality * 7) / 9);
    const int levels = (1 << bits) - 1;
    const int q = static_cast<int>((static_cast<unsigned int>(v) * levels + 127) / 255);
    const int back = (q * 255 + levels / 2) / levels;
    return static_cast<uint8_t>(std::clamp(back, 0, 255));
}

static void applyQuality(std::vector<uint8_t> &rgb, int quality)
{
    for (size_t i = 0; i + 2 < rgb.size(); i += 3)
    {
        rgb[i + 0] = quantizeChannel(rgb[i + 0], quality);
        rgb[i + 1] = quantizeChannel(rgb[i + 1], quality);
        rgb[i + 2] = quantizeChannel(rgb[i + 2], quality);
    }
}

static inline uint32_t rgbKey(uint8_t r, uint8_t g, uint8_t b)
{
    return (static_cast<uint32_t>(r) << 16) | (static_cast<uint32_t>(g) << 8) | b;
}

static std::vector<RGB> buildPalette(const std::vector<uint8_t> &frame)
{
    std::unordered_map<uint32_t, uint32_t> hist;
    hist.reserve(1 << 15);

    for (size_t i = 0; i + 2 < frame.size(); i += 3)
        hist[rgbKey(frame[i], frame[i + 1], frame[i + 2])]++;

    std::vector<std::pair<uint32_t, uint32_t>> items;
    items.reserve(hist.size());
    for (const auto &kv : hist)
        items.push_back(kv);

    std::sort(items.begin(), items.end(), [](const auto &a, const auto &b) {
        if (a.second != b.second)
            return a.second > b.second;
        return a.first < b.first;
    });

    std::vector<RGB> palette;
    palette.reserve(256);
    for (size_t i = 0; i < items.size() && palette.size() < 256; ++i)
    {
        const uint32_t key = items[i].first;
        palette.push_back(RGB{
            static_cast<uint8_t>((key >> 16) & 0xFF),
            static_cast<uint8_t>((key >> 8) & 0xFF),
            static_cast<uint8_t>(key & 0xFF)});
    }

    for (int r = 0; palette.size() < 256 && r < 8; ++r)
        for (int g = 0; palette.size() < 256 && g < 8; ++g)
            for (int b = 0; palette.size() < 256 && b < 4; ++b)
                palette.push_back(RGB{static_cast<uint8_t>((r * 255) / 7), static_cast<uint8_t>((g * 255) / 7), static_cast<uint8_t>((b * 255) / 3)});

    while (palette.size() < 256)
        palette.push_back(RGB{0, 0, 0});

    return palette;
}

// Quantize the whole sequence so that a retained index keeps its RGB value.
// Splitting the greatest weighted variance reserves shades for highlights
// even when none of their individual RGB triples occurs particularly often.
static std::vector<RGB> buildSequencePalette(const std::vector<std::vector<uint8_t>> &frames)
{
    struct Bin {
        uint64_t count = 0;
        std::array<uint64_t, 3> sum{};
        int channel(int axis) const { return static_cast<int>((sum[axis] + count / 2) / count); }
    };
    std::vector<Bin> bins(32 * 32 * 32);
    for (const auto &frame : frames)
        for (size_t i = 0; i < frame.size(); i += 3) {
            auto &bin = bins[((frame[i] >> 3) * 32 + (frame[i + 1] >> 3)) * 32 + (frame[i + 2] >> 3)];
            ++bin.count;
            for (int c = 0; c < 3; ++c) bin.sum[c] += frame[i + c];
        }
    std::erase_if(bins, [](const Bin &b) { return b.count == 0; });

    struct Box {
        size_t begin, end;
        RGB color;
        int axis, split;
        double variance;
    };
    auto measure = [&](size_t begin, size_t end) {
        Bin total;
        std::array<double, 3> sums{}, squares{};
        for (size_t i = begin; i < end; ++i) {
            const auto &bin = bins[i];
            total.count += bin.count;
            for (int c = 0; c < 3; ++c) {
                total.sum[c] += bin.sum[c];
                double value = bin.channel(c);
                sums[c] += value * bin.count;
                squares[c] += value * value * bin.count;
            }
        }
        Box box{begin, end, {uint8_t(total.channel(0)), uint8_t(total.channel(1)),
                             uint8_t(total.channel(2))}, 0, 0, 0};
        for (int c = 0; c < 3; ++c) {
            const double mean = sums[c] / total.count;
            const double variance = squares[c] - mean * sums[c];
            if (variance > box.variance) {
                box.axis = c;
                box.split = static_cast<int>(mean);
                box.variance = variance;
            }
        }
        return box;
    };
    std::vector<Box> boxes{measure(0, bins.size())};
    while (boxes.size() < 256) {
        auto box = std::max_element(boxes.begin(), boxes.end(),
            [](const Box &a, const Box &b) { return a.variance < b.variance; });
        if (box->variance <= 0) break;
        const size_t end = box->end;
        const size_t mid = std::partition(bins.begin() + box->begin, bins.begin() + end,
            [&](const Bin &b) { return b.channel(box->axis) <= box->split; }) - bins.begin();
        if (mid == box->begin || mid == end) {
            box->variance = 0;
            continue;
        }
        *box = measure(box->begin, mid);
        boxes.push_back(measure(mid, end));
    }
    std::vector<RGB> palette;
    for (const auto &box : boxes) palette.push_back(box.color);
    palette.resize(256, boxes.front().color);
    return palette;
}

static uint8_t nearestPaletteIndex(const std::vector<RGB> &palette, uint8_t r, uint8_t g, uint8_t b, int *outError = nullptr)
{
    int best = std::numeric_limits<int>::max();
    uint8_t bestIdx = 0;
    for (size_t i = 0; i < palette.size(); ++i)
    {
        const int dr = static_cast<int>(r) - static_cast<int>(palette[i].r);
        const int dg = static_cast<int>(g) - static_cast<int>(palette[i].g);
        const int db = static_cast<int>(b) - static_cast<int>(palette[i].b);
        const int d = dr * dr + dg * dg + db * db;
        if (d < best)
        {
            best = d;
            bestIdx = static_cast<uint8_t>(i);
            if (d == 0)
                break;
        }
    }
    if (outError)
        *outError = best;
    return bestIdx;
}

static std::vector<uint8_t> rgbToIndexed(const std::vector<uint8_t> &rgb, const std::vector<RGB> &palette)
{
    std::vector<uint8_t> idx(rgb.size() / 3);
    std::unordered_map<uint32_t, uint8_t> cache;
    cache.reserve(1 << 15);

    for (size_t i = 0, p = 0; i + 2 < rgb.size(); i += 3, ++p)
    {
        const uint8_t r = rgb[i + 0];
        const uint8_t g = rgb[i + 1];
        const uint8_t b = rgb[i + 2];
        const uint32_t key = rgbKey(r, g, b);
        const auto it = cache.find(key);
        if (it != cache.end())
        {
            idx[p] = it->second;
        }
        else
        {
            const uint8_t found = nearestPaletteIndex(palette, r, g, b);
            cache.emplace(key, found);
            idx[p] = found;
        }
    }
    return idx;
}

static inline uint16_t readLE16(const uint8_t *p)
{
    return static_cast<uint16_t>(p[0]) | (static_cast<uint16_t>(p[1]) << 8);
}

static inline void writeLE16(std::vector<uint8_t> &out, uint16_t v)
{
    out.push_back(static_cast<uint8_t>(v & 0xFF));
    out.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
}

static void writeLE16Ptr(uint8_t *p, uint16_t v)
{
    p[0] = static_cast<uint8_t>(v & 0xFF);
    p[1] = static_cast<uint8_t>((v >> 8) & 0xFF);
}

static void writeLE32Ptr(uint8_t *p, uint32_t v)
{
    p[0] = static_cast<uint8_t>(v & 0xFF);
    p[1] = static_cast<uint8_t>((v >> 8) & 0xFF);
    p[2] = static_cast<uint8_t>((v >> 16) & 0xFF);
    p[3] = static_cast<uint8_t>((v >> 24) & 0xFF);
}

static std::vector<uint8_t> lzssCompress(const std::vector<uint8_t> &inputData, uint8_t lengthMask, uint8_t lengthBits)
{
    const size_t maxDistance = 0xFFFFu >> lengthBits;
    const size_t maxLength = static_cast<size_t>(lengthMask) + 3u;
    constexpr size_t threshold = 3;
    // Index previous occurrences of the first byte. Keep nearest-first search
    // and historical tie breaking without scanning every unrelated distance.
    const size_t none = std::numeric_limits<size_t>::max();
    std::array<size_t, 256> last;
    last.fill(none);
    std::vector<size_t> previous(inputData.size());
    for (size_t i = 0; i < inputData.size(); ++i) {
        previous[i] = last[inputData[i]];
        last[inputData[i]] = i;
    }

    std::vector<uint8_t> compressedData;
    compressedData.reserve(inputData.size() / 2 + 16);
    size_t pos = 0;
    bool terminated = false;

    while (!terminated)
    {
        uint8_t flags = 0;
        const size_t flagsPos = compressedData.size();
        compressedData.push_back(0);

        for (int i = 0; i < 8; ++i)
        {
            if (pos == inputData.size())
            {
                // A zero match token is the native end marker. It must occupy
                // a clear-flag item; when the preceding group used all eight
                // items this deliberately creates a new control byte.
                compressedData.push_back(0);
                compressedData.push_back(0);
                terminated = true;
                break;
            }

            size_t maxMatchLength = 0;
            size_t matchDistance = 0;

            const size_t distanceLimit = std::min(pos, maxDistance);
            for (size_t candidate = previous[pos]; candidate != none; candidate = previous[candidate])
            {
                const size_t distance = pos - candidate;
                if (distance > distanceLimit)
                    break;

                size_t matchLength = 0;
                while (matchLength < maxLength && pos + matchLength < inputData.size() &&
                       inputData[pos + matchLength - distance] == inputData[pos + matchLength])
                    ++matchLength;

                if (matchLength > maxMatchLength)
                {
                    maxMatchLength = matchLength;
                    matchDistance = distance;
                }
                if (maxMatchLength == maxLength)
                    break;
            }

            if (maxMatchLength >= threshold)
            {
                const uint16_t token = static_cast<uint16_t>(
                    (matchDistance << lengthBits) | (maxMatchLength - threshold));
                compressedData.push_back(static_cast<uint8_t>(token & 0xFF));
                compressedData.push_back(static_cast<uint8_t>((token >> 8) & 0xFF));
                pos += maxMatchLength;
            }
            else
            {
                compressedData.push_back(inputData[pos++]);
                flags |= (1 << i);
            }
        }
        compressedData[flagsPos] = flags;
    }

    return compressedData;
}

static std::vector<uint8_t> lzssDecompressForValidation(std::span<const uint8_t> encoded,
                                                        uint8_t lengthMask, uint8_t lengthBits)
{
    auto decoded = lzssDecompressChecked(encoded, lengthMask, lengthBits, 16 * 1024 * 1024);
    if (!decoded)
        throw std::runtime_error(decoded.error());
    return std::move(*decoded);
}

static std::vector<uint8_t> encodeStill0x20(const std::vector<uint8_t> &indexed,
                                            const std::vector<RGB> &palette,
                                            int width,
                                            int height)
{
    const int tilesX = width / 4;
    const int tilesY = height / 4;

    std::vector<uint8_t> out;
    out.reserve(6 + 768 + static_cast<size_t>(tilesX) * static_cast<size_t>(tilesY) * 4);

    writeLE16(out, static_cast<uint16_t>(tilesX));
    writeLE16(out, static_cast<uint16_t>(tilesY));
    writeLE16(out, 8);

    for (const auto &c : palette)
    {
        out.push_back(c.r);
        out.push_back(c.g);
        out.push_back(c.b);
    }

    std::array<uint8_t, 16> tile{};

    for (int ty = 0; ty < tilesY; ++ty)
    {
        for (int tx = 0; tx < tilesX; ++tx)
        {
            std::map<uint8_t, int> count;
            for (int py = 0; py < 4; ++py)
            {
                for (int px = 0; px < 4; ++px)
                {
                    const size_t idx = static_cast<size_t>((ty * 4 + py) * width + (tx * 4 + px));
                    const uint8_t v = indexed[idx];
                    tile[py * 4 + px] = v;
                    count[v]++;
                }
            }

            uint8_t c0 = tile[0];
            uint8_t c1 = tile[0];
            int bestA = -1;
            int bestB = -1;
            for (const auto &[k, v] : count)
            {
                if (v > bestA)
                {
                    bestB = bestA;
                    c1 = c0;
                    bestA = v;
                    c0 = k;
                }
                else if (v > bestB)
                {
                    bestB = v;
                    c1 = k;
                }
            }

            uint16_t map = 0;
            for (int i = 0; i < 16; ++i)
            {
                map <<= 1;
                const uint8_t v = tile[i];
                auto distance = [&](uint8_t index) {
                    const auto a = palette[v], b = palette[index];
                    const int dr = int(a.r) - b.r, dg = int(a.g) - b.g, db = int(a.b) - b.b;
                    return dr * dr + dg * dg + db * db;
                };
                const bool pickC1 = v == c1 || (v != c0 && distance(c1) < distance(c0));
                if (pickC1)
                    map |= 1;
            }

            out.push_back(c1);
            out.push_back(c0);
            writeLE16(out, map);
        }
    }

    return out;
}

static bool tileEqual(const std::vector<uint8_t> &a,
                      const std::vector<uint8_t> &b,
                      int width,
                      int tileX,
                      int tileY)
{
    for (int py = 0; py < 4; ++py)
        for (int px = 0; px < 4; ++px)
        {
            const size_t idx = static_cast<size_t>((tileY * 4 + py) * width + (tileX * 4 + px));
            if (a[idx] != b[idx])
                return false;
        }
    return true;
}

static bool tileSolid(const std::vector<uint8_t> &frame,
                      int width,
                      int tileX,
                      int tileY,
                      uint8_t &color)
{
    const size_t base = static_cast<size_t>((tileY * 4) * width + (tileX * 4));
    const uint8_t c = frame[base];
    for (int py = 0; py < 4; ++py)
        for (int px = 0; px < 4; ++px)
        {
            const size_t idx = static_cast<size_t>((tileY * 4 + py) * width + (tileX * 4 + px));
            if (frame[idx] != c)
                return false;
        }
    color = c;
    return true;
}

static void readTile(const std::vector<uint8_t> &frame,
                     int width,
                     int tileX,
                     int tileY,
                     std::array<uint8_t, 16> &tile)
{
    for (int py = 0; py < 4; ++py)
        for (int px = 0; px < 4; ++px)
        {
            const size_t idx = static_cast<size_t>((tileY * 4 + py) * width + (tileX * 4 + px));
            tile[py * 4 + px] = frame[idx];
        }
}

static void emitGeneric2Color(std::vector<uint8_t> &out,
                              uint16_t map,
                              uint8_t c0,
                              uint8_t c1)
{
    // Generic maps are recognized by a first byte >= 0x80. Complementing
    // the map and swapping colours preserves every pixel while disambiguating.
    if ((map & 0x80) == 0) {
        map = static_cast<uint16_t>(~map);
        std::swap(c0, c1);
    }
    out.push_back(static_cast<uint8_t>(map & 0xFF));
    out.push_back(static_cast<uint8_t>((map >> 8) & 0xFF));
    out.push_back(c1);
    out.push_back(c0);
}

static void emitTile(std::vector<uint8_t> &out,
                     const std::array<uint8_t, 16> &tile,
                     const std::unordered_map<uint16_t, uint8_t> &mapToOpcode,
                     EncodeStats &stats)
{
    std::array<uint8_t, 16> unique{};
    int uniqueCount = 0;

    for (int i = 0; i < 16; ++i)
    {
        bool found = false;
        for (int j = 0; j < uniqueCount; ++j)
            if (unique[j] == tile[i])
            {
                found = true;
                break;
            }
        if (!found)
        {
            unique[uniqueCount++] = tile[i];
            if (uniqueCount > 2)
                break;
        }
    }

    if (uniqueCount <= 2)
    {
        const uint8_t c0 = unique[0];
        const uint8_t c1 = (uniqueCount == 1) ? unique[0] : unique[1];
        uint16_t map = 0;
        for (int i = 0; i < 16; ++i)
        {
            map <<= 1;
            if (tile[i] == c1)
                map |= 1;
        }

        auto it = mapToOpcode.find(map);
        if (it != mapToOpcode.end())
        {
            out.push_back(it->second);
            out.push_back(c1);
            out.push_back(c0);
            stats.opMap++;
            return;
        }

        emitGeneric2Color(out, map, c0, c1);
        stats.opGeneric++;
        return;
    }

    // Three or more indices require the lossless sixteen-index opcode.
    out.push_back(0x60);
    for (int i = 0; i < 16; ++i)
        out.push_back(tile[i]);
    stats.op60++;
}

static std::vector<uint8_t> encodeDeltaImageOps(const std::vector<uint8_t> &prev,
                                                 const std::vector<uint8_t> &cur,
                                                 int width,
                                                 int height,
                                                 EncodeStats &stats)
{
    const int tilesX = width / 4;
    const int tilesY = height / 4;

    std::unordered_map<uint16_t, uint8_t> mapToOpcode;
    mapToOpcode.reserve(128);
    for (int op = 0; op <= 0x5F; ++op)
    {
        const uint16_t map = vdxTileMap(static_cast<uint8_t>(op));
        if (mapToOpcode.find(map) == mapToOpcode.end())
            mapToOpcode.emplace(map, static_cast<uint8_t>(op));
    }

    std::vector<uint8_t> out;
    out.reserve(static_cast<size_t>(tilesX) * static_cast<size_t>(tilesY));

    std::array<uint8_t, 16> tile{};

    for (int ty = 0; ty < tilesY; ++ty)
    {
        for (int tx = 0; tx < tilesX;)
        {
            if (tileEqual(prev, cur, width, tx, ty))
            {
                int run = 0;
                while (tx + run < tilesX && run < 9 && tileEqual(prev, cur, width, tx + run, ty))
                    ++run;
                if (run > 0)
                {
                    out.push_back(static_cast<uint8_t>(0x62 + run));
                    tx += run;
                    stats.opSkip++;
                    continue;
                }
            }

            uint8_t solidColor = 0;
            if (tileSolid(cur, width, tx, ty, solidColor))
            {
                int run = 0;
                while (tx + run < tilesX && run < 10)
                {
                    if (tileEqual(prev, cur, width, tx + run, ty))
                        break;
                    uint8_t c = 0;
                    if (!tileSolid(cur, width, tx + run, ty, c) || c != solidColor)
                        break;
                    ++run;
                }
                if (run >= 2)
                {
                    out.push_back(static_cast<uint8_t>(0x6B + run));
                    out.push_back(solidColor);
                    tx += run;
                    stats.opSolidRun++;
                    continue;
                }
            }

            std::array<uint8_t, 10> seqColors{};
            int seqLen = 0;
            while (tx + seqLen < tilesX && seqLen < 10)
            {
                if (tileEqual(prev, cur, width, tx + seqLen, ty))
                    break;
                uint8_t c = 0;
                if (!tileSolid(cur, width, tx + seqLen, ty, c))
                    break;
                seqColors[seqLen++] = c;
            }
            if (seqLen >= 2)
            {
                out.push_back(static_cast<uint8_t>(0x75 + seqLen));
                for (int i = 0; i < seqLen; ++i)
                    out.push_back(seqColors[i]);
                tx += seqLen;
                stats.opSolidSeq++;
                continue;
            }
            if (seqLen == 1) {
                out.push_back(0x6C);
                out.push_back(seqColors[0]);
                ++tx;
                stats.opSolidRun++;
                continue;
            }

            readTile(cur, width, tx, ty, tile);
            emitTile(out, tile, mapToOpcode, stats);
            ++tx;
        }

        // DOS V.EXE advances to its end-of-frame row-table sentinel only
        // through 0x61 (1000:121D -> 10B8/10BF). Terminate the LAST row too.
        out.push_back(0x61);
        stats.op61++;
    }

    return out;
}

static std::vector<uint8_t> makeLocalPaletteSection(const std::vector<uint8_t> &rgb,
                                                     std::vector<RGB> &palette,
                                                     int maxUpdates,
                                                     EncodeStats &stats)
{
    std::vector<uint8_t> section;
    if (maxUpdates <= 0)
    {
        writeLE16(section, 0);
        return section;
    }

    struct Candidate
    {
        uint32_t key;
        int freq;
        int err;
    };

    std::unordered_map<uint32_t, int> freq;
    freq.reserve(1 << 14);
    for (size_t i = 0; i + 2 < rgb.size(); i += 3)
        freq[rgbKey(rgb[i], rgb[i + 1], rgb[i + 2])]++;

    std::vector<Candidate> cand;
    cand.reserve(freq.size());
    for (const auto &[k, f] : freq)
    {
        const uint8_t r = static_cast<uint8_t>((k >> 16) & 0xFF);
        const uint8_t g = static_cast<uint8_t>((k >> 8) & 0xFF);
        const uint8_t b = static_cast<uint8_t>(k & 0xFF);
        int err = 0;
        (void)nearestPaletteIndex(palette, r, g, b, &err);
        if (err > 0)
            cand.push_back({k, f, err});
    }

    std::sort(cand.begin(), cand.end(), [](const Candidate &a, const Candidate &b) {
        const long long wa = static_cast<long long>(a.freq) * static_cast<long long>(a.err);
        const long long wb = static_cast<long long>(b.freq) * static_cast<long long>(b.err);
        if (wa != wb)
            return wa > wb;
        return a.key < b.key;
    });

    std::array<bool, 256> updated{};
    int slot = 255;
    int used = 0;
    for (const auto &c : cand)
    {
        if (used >= maxUpdates || slot < 0)
            break;

        const uint8_t r = static_cast<uint8_t>((c.key >> 16) & 0xFF);
        const uint8_t g = static_cast<uint8_t>((c.key >> 8) & 0xFF);
        const uint8_t b = static_cast<uint8_t>(c.key & 0xFF);

        palette[static_cast<size_t>(slot)] = RGB{r, g, b};
        updated[static_cast<size_t>(slot)] = true;
        --slot;
        ++used;
    }

    if (used == 0)
    {
        writeLE16(section, 0);
        return section;
    }

    std::array<uint8_t, 32> map{};
    std::vector<uint8_t> entries;
    entries.reserve(static_cast<size_t>(used) * 3);

    for (int group = 0; group < 16; ++group)
    {
        uint16_t bits = 0;
        for (int bit = 0; bit < 16; ++bit)
        {
            const int idx = group * 16 + bit;
            if (updated[static_cast<size_t>(idx)])
                bits |= static_cast<uint16_t>(0x8000u >> bit);
        }
        map[static_cast<size_t>(group * 2 + 0)] = static_cast<uint8_t>(bits & 0xFF);
        map[static_cast<size_t>(group * 2 + 1)] = static_cast<uint8_t>((bits >> 8) & 0xFF);
    }

    for (int group = 0; group < 16; ++group)
    {
        const uint16_t bits = readLE16(&map[static_cast<size_t>(group * 2)]);
        for (int bit = 0; bit < 16; ++bit)
        {
            if ((bits & (0x8000u >> bit)) == 0)
                continue;
            const int idx = group * 16 + bit;
            const RGB c = palette[static_cast<size_t>(idx)];
            entries.push_back(c.r);
            entries.push_back(c.g);
            entries.push_back(c.b);
        }
    }

    const uint16_t localSize = static_cast<uint16_t>(32 + entries.size());
    writeLE16(section, localSize);
    section.insert(section.end(), map.begin(), map.end());
    section.insert(section.end(), entries.begin(), entries.end());

    stats.localPaletteUpdates += static_cast<size_t>(used);
    return section;
}

static std::vector<uint8_t> encodeDelta0x25WithLocalPalette(const std::vector<uint8_t> &prev,
                                                            const std::vector<uint8_t> &cur,
                                                            int width,
                                                            int height,
                                                            const std::vector<uint8_t> &localPaletteSection,
                                                            EncodeStats &stats)
{
    std::vector<uint8_t> out = localPaletteSection;
    const auto ops = encodeDeltaImageOps(prev, cur, width, height, stats);
    out.insert(out.end(), ops.begin(), ops.end());
    return out;
}

struct WavDecoded
{
    uint32_t sampleRate = 22050;
    uint16_t channels = 1;
    uint16_t bitsPerSample = 8;
    std::vector<uint8_t> pcm;
};

static uint32_t readLE32At(const std::vector<uint8_t> &b, size_t off)
{
    return static_cast<uint32_t>(b[off]) |
           (static_cast<uint32_t>(b[off + 1]) << 8) |
           (static_cast<uint32_t>(b[off + 2]) << 16) |
           (static_cast<uint32_t>(b[off + 3]) << 24);
}

static uint16_t readLE16At(const std::vector<uint8_t> &b, size_t off)
{
    return static_cast<uint16_t>(b[off]) | (static_cast<uint16_t>(b[off + 1]) << 8);
}

static WavDecoded loadWav(const std::string &path)
{
    std::ifstream in(path, std::ios::binary);
    if (!in)
        throw std::runtime_error("Failed to open WAV: " + path);

    in.seekg(0, std::ios::end);
    const size_t size = static_cast<size_t>(in.tellg());
    in.seekg(0, std::ios::beg);
    std::vector<uint8_t> data(size);
    in.read(reinterpret_cast<char *>(data.data()), static_cast<std::streamsize>(size));

    if (size < 44 || std::string_view(reinterpret_cast<const char *>(data.data()), 4) != "RIFF" ||
        std::string_view(reinterpret_cast<const char *>(data.data() + 8), 4) != "WAVE")
        throw std::runtime_error("Invalid WAV RIFF header: " + path);

    const size_t riffEnd = size_t(readLE32At(data, 4)) + 8;
    if (riffEnd < 12 || riffEnd > size)
        throw std::runtime_error("Truncated WAV RIFF payload: " + path);
    uint16_t audioFormat = 0;
    uint16_t channels = 1;
    uint32_t sampleRate = 22050;
    uint16_t bitsPerSample = 8;
    std::vector<uint8_t> pcm;
    bool hasFormat = false, hasData = false;

    size_t off = 12;
    while (off < riffEnd)
    {
        if (riffEnd - off < 8)
            throw std::runtime_error("Truncated WAV chunk header: " + path);
        const uint32_t chunkSize = readLE32At(data, off + 4);
        const size_t chunkStart = off + 8;
        if (chunkSize > riffEnd - chunkStart)
            throw std::runtime_error("Truncated WAV chunk payload: " + path);

        const std::string_view id(reinterpret_cast<const char *>(data.data() + off), 4);
        if (id == "fmt ")
        {
            if (chunkSize < 16)
                throw std::runtime_error("Invalid WAV fmt chunk: " + path);
            audioFormat = readLE16At(data, chunkStart + 0);
            channels = readLE16At(data, chunkStart + 2);
            sampleRate = readLE32At(data, chunkStart + 4);
            bitsPerSample = readLE16At(data, chunkStart + 14);
            if (!channels || channels > 32 || !sampleRate ||
                (bitsPerSample != 8 && bitsPerSample != 16) ||
                readLE16At(data, chunkStart + 12) != channels * (bitsPerSample / 8))
                throw std::runtime_error("Invalid WAV PCM format: " + path);
            hasFormat = true;
        }
        else if (id == "data")
        {
            pcm.insert(pcm.end(), data.begin() + static_cast<std::ptrdiff_t>(chunkStart),
                       data.begin() + static_cast<std::ptrdiff_t>(chunkStart + chunkSize));
            hasData = true;
        }

        off = chunkStart + chunkSize + (chunkSize & 1u);
        // Some PCM writers omit the final odd data padding byte.
        if (chunkStart + chunkSize == riffEnd)
            off = riffEnd;
    }

    if (!hasFormat || audioFormat != 1)
        throw std::runtime_error("Only PCM WAV is supported for --wav");
    if (!hasData || pcm.empty() || pcm.size() % (channels * (bitsPerSample / 8)))
        throw std::runtime_error("WAV data is empty or contains a partial PCM frame");

    return WavDecoded{sampleRate, channels, bitsPerSample, std::move(pcm)};
}

static std::vector<uint8_t> convertToU8Mono22050(const WavDecoded &wav)
{
    std::vector<int16_t> mono16;

    const int bytesPerSample = wav.bitsPerSample / 8;
    if (bytesPerSample != 1 && bytesPerSample != 2)
        throw std::runtime_error("Unsupported WAV bit depth; expected 8 or 16-bit PCM");

    const size_t frameCount = wav.pcm.size() / (bytesPerSample * wav.channels);
    mono16.resize(frameCount);

    size_t src = 0;
    for (size_t i = 0; i < frameCount; ++i)
    {
        int accum = 0;
        for (uint16_t ch = 0; ch < wav.channels; ++ch)
        {
            int sample = 0;
            if (bytesPerSample == 1)
            {
                sample = (static_cast<int>(wav.pcm[src]) - 128) * 256;
                src += 1;
            }
            else
            {
                const int16_t s = static_cast<int16_t>(static_cast<uint16_t>(wav.pcm[src]) |
                                                       (static_cast<uint16_t>(wav.pcm[src + 1]) << 8));
                sample = s;
                src += 2;
            }
            accum += sample;
        }
        mono16[i] = static_cast<int16_t>(accum / std::max<int>(1, wav.channels));
    }

    std::vector<int16_t> resampled16;
    if (wav.sampleRate == 22050)
    {
        resampled16 = std::move(mono16);
    }
    else
    {
        const double ratio = 22050.0 / static_cast<double>(wav.sampleRate);
        const size_t outCount = static_cast<size_t>(mono16.size() * ratio);
        resampled16.resize(outCount);
        for (size_t i = 0; i < outCount; ++i)
        {
            const size_t srcIdx = std::min(mono16.size() - 1, static_cast<size_t>(i / ratio));
            resampled16[i] = mono16[srcIdx];
        }
    }

    std::vector<uint8_t> out(resampled16.size());
    for (size_t i = 0; i < resampled16.size(); ++i)
    {
        const int s = static_cast<int>(resampled16[i]);
        out[i] = static_cast<uint8_t>(std::clamp((s >> 8) + 128, 0, 255));
    }
    return out;
}

static void writeVDX(const std::string &path,
                     int fps,
                     const std::vector<Block> &blocks,
                     bool compress,
                     uint8_t lengthMask,
                     uint8_t lengthBits)
{
    std::ofstream out(path, std::ios::binary);
    if (!out)
        throw std::runtime_error("Failed to open output: " + path);
    out.exceptions(std::ios::badbit | std::ios::failbit);

    std::array<uint8_t, 8> header{0x67, 0x92};
    writeLE16Ptr(header.data() + 6, static_cast<uint16_t>(fps));
    out.write(reinterpret_cast<const char *>(header.data()), header.size());

    for (const auto &b : blocks)
    {
        std::vector<uint8_t> compressed;
        std::span<const uint8_t> payload = b.data;
        uint8_t coding = 0x67;
        uint8_t lm = 0;
        uint8_t lb = 0;

        if (compress && !payload.empty())
        {
            compressed = lzssCompress(b.data, lengthMask, lengthBits);
            if (lzssDecompressForValidation(compressed, lengthMask, lengthBits) != b.data)
                throw std::runtime_error("Internal LZSS round-trip validation failed");
            // An incompressible, DOS-sized delta can expand past the reader's limit.
            if (b.type != 0x25 || b.data.size() > kDosDeltaBudget || compressed.size() <= kDosDeltaBudget)
            {
                payload = compressed;
                coding = 0x77;
                lm = lengthMask;
                lb = lengthBits;
            }
        }

        if (payload.size() > std::numeric_limits<uint32_t>::max())
            throw std::runtime_error("VDX chunk exceeds 32-bit size field");
        std::array<uint8_t, 8> chunkHeader{b.type, coding, 0, 0, 0, 0, lm, lb};
        writeLE32Ptr(chunkHeader.data() + 2, static_cast<uint32_t>(payload.size()));
        out.write(reinterpret_cast<const char *>(chunkHeader.data()), chunkHeader.size());
        if (!payload.empty())
            out.write(reinterpret_cast<const char *>(payload.data()), static_cast<std::streamsize>(payload.size()));
    }
    out.close();
}

static std::vector<uint8_t> readBinaryFile(const std::string &path)
{
    std::ifstream in(path, std::ios::binary);
    if (!in)
        throw std::runtime_error("Failed to open file: " + path);
    in.seekg(0, std::ios::end);
    const size_t size = static_cast<size_t>(in.tellg());
    in.seekg(0, std::ios::beg);
    in.exceptions(std::ios::badbit | std::ios::failbit);
    std::vector<uint8_t> data(size);
    if (size > 0)
        in.read(reinterpret_cast<char *>(data.data()), static_cast<std::streamsize>(size));
    return data;
}

static std::string checkedRlName(const std::string &name)
{
    if (name.empty() || name.size() > 12 || name == "." || name == ".." ||
        name.find_first_of("/\\:") != std::string::npos ||
        std::any_of(name.begin(), name.end(), [](unsigned char c) { return c < 32 || c > 126; }))
        throw std::runtime_error("Invalid RL resource basename: " + name);
    auto key = name;
    std::transform(key.begin(), key.end(), key.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return key;
}

static std::vector<uint8_t> readArchivePayload(const std::string &path, bool macbinary)
{
    auto bytes = readBinaryFile(path);
    if (!macbinary) return bytes;
    // MacBinary stores fork lengths in big endian; RL offsets still use the
    // original little-endian format and are relative to the data fork.
    if (bytes.size() < 128 || bytes[0] != 0 || bytes[1] == 0 || bytes[1] > 63 ||
        bytes[74] != 0 || bytes[82] != 0)
        throw std::runtime_error("Invalid MacBinary header: " + path);
    const auto be32 = [&](size_t p) -> uint32_t {
        return (uint32_t(bytes[p]) << 24) | (uint32_t(bytes[p + 1]) << 16) |
               (uint32_t(bytes[p + 2]) << 8) | bytes[p + 3];
    };
    const size_t length = be32(83);
    const size_t secondary = (size_t(bytes[120]) << 8) | bytes[121];
    const size_t start = 128 + ((secondary + 127) / 128) * 128;
    if (start > bytes.size() || length > bytes.size() - start)
        throw std::runtime_error("Truncated MacBinary data fork: " + path);
    return std::vector<uint8_t>(bytes.begin() + start, bytes.begin() + start + length);
}

static std::vector<RLEntry> readArchiveIndex(const std::string &path)
{
    auto entries = parseRLFile(path, false);
    if (!entries)
        throw std::runtime_error(entries.error());
    return std::move(*entries);
}

static bool archiveEntryInRange(const RLEntry &entry, size_t archiveSize)
{
    return entry.offset <= archiveSize && entry.length <= archiveSize - entry.offset;
}

static std::string defaultGjdPathFromRl(const std::string &rlPath)
{
    fs::path path(rlPath);
    path.replace_extension(".GJD");
    return path.string();
}

struct FntGlyph
{
    uint8_t width = 0;
    uint8_t leadingRows = 0;
    std::vector<uint8_t> pixels;
};

struct FntFile
{
    std::array<uint8_t, 128> charMap{};
    std::vector<FntGlyph> glyphs;
};

static bool isPrintableAscii(uint8_t c)
{
    return c >= 32 && c <= 126;
}

static std::string asciiDescribe(uint8_t c)
{
    if (isPrintableAscii(c) && c != '\\')
        return std::string("'") + static_cast<char>(c) + "'";
    std::ostringstream oss;
    oss << "0x" << std::hex << std::uppercase;
    if (c < 16)
        oss << '0';
    oss << static_cast<int>(c);
    return oss.str();
}

static uint32_t readLE32Ptr(const uint8_t *p)
{
    return static_cast<uint32_t>(p[0]) |
           (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) |
           (static_cast<uint32_t>(p[3]) << 24);
}

static std::vector<uint8_t> readBinaryRequired(const std::string &path)
{
    std::vector<uint8_t> data = readBinaryFile(path);
    if (data.empty())
        throw std::runtime_error("File is empty: " + path);
    return data;
}

static FntFile parseGroovieFnt(const std::string &path)
{
    const std::vector<uint8_t> bytes = readBinaryRequired(path);
    if (bytes.size() < 128 + 2)
        throw std::runtime_error("FNT too small: " + path);

    FntFile out;
    std::copy(bytes.begin(), bytes.begin() + 128, out.charMap.begin());

    uint8_t maxIndex = 0;
    for (uint8_t v : out.charMap)
        if (v > maxIndex)
            maxIndex = v;
    const size_t tableStart = 128;
    const size_t firstRecord = readLE16(bytes.data() + tableStart);
    if (firstRecord < tableStart + 2 || (firstRecord - tableStart) % 2)
        throw std::runtime_error("FNT first record does not define a word offset table");
    const size_t glyphCount = (firstRecord - tableStart) / 2;
    if (glyphCount > 256 || glyphCount <= maxIndex)
        throw std::runtime_error("FNT character map references beyond the offset table");
    const size_t tableBytes = glyphCount * 2;
    if (bytes.size() < tableStart + tableBytes)
        throw std::runtime_error("FNT truncated offset table: " + path);

    std::vector<uint16_t> offsets(glyphCount);
    for (size_t i = 0; i < glyphCount; ++i)
        offsets[i] = readLE16(bytes.data() + tableStart + i * 2);

    const uint16_t recordsStart = static_cast<uint16_t>(tableStart + tableBytes);
    if (offsets.empty() || offsets[0] < recordsStart)
        throw std::runtime_error("FNT invalid first glyph offset: " + path);
    for (size_t i = 1; i < offsets.size(); ++i)
    {
        if (offsets[i] <= offsets[i - 1])
            throw std::runtime_error("FNT offsets not strictly increasing: " + path);
    }
    if (offsets.back() >= bytes.size())
        throw std::runtime_error("FNT final offset outside file: " + path);

    out.glyphs.reserve(glyphCount);
    for (size_t i = 0; i < glyphCount; ++i)
    {
        const size_t start = offsets[i];
        const size_t end = (i + 1 < glyphCount) ? offsets[i + 1] : bytes.size();
        if (end <= start || end - start < 3)
            throw std::runtime_error("FNT glyph record too small at index " + std::to_string(i));

        FntGlyph g;
        g.width = bytes[start + 0];
        g.leadingRows = bytes[start + 1];
        if (g.width == 0)
            throw std::runtime_error("FNT glyph width is zero at index " + std::to_string(i));

        if (bytes[end - 1] != 0xff || end - start < 3u + g.width)
            throw std::runtime_error("Missing glyph row or FF terminator");
        g.pixels.assign(bytes.begin() + static_cast<std::ptrdiff_t>(start + 2),
                        bytes.begin() + static_cast<std::ptrdiff_t>(end - 1));
        if ((g.pixels.size() % g.width) != 0)
            throw std::runtime_error("FNT glyph payload does not divide by width at index " + std::to_string(i));

        out.glyphs.push_back(std::move(g));
    }

    return out;
}

static std::vector<uint8_t> buildGroovieFntBytes(const FntFile &fnt)
{
    if (fnt.glyphs.empty() || fnt.glyphs.size() > 256)
        throw std::runtime_error("FNT requires 1..256 glyphs");

    uint8_t maxIndex = 0;
    for (uint8_t v : fnt.charMap)
        if (v > maxIndex)
            maxIndex = v;
    if (static_cast<size_t>(maxIndex) >= fnt.glyphs.size())
        throw std::runtime_error("Character map references missing glyph index");

    const size_t tableStart = 128;
    const size_t tableBytes = fnt.glyphs.size() * 2;
    const size_t recordsStart = tableStart + tableBytes;
    if (recordsStart > 0xFFFF)
        throw std::runtime_error("FNT header/table exceeds 16-bit offset range");

    std::vector<uint8_t> out(recordsStart, 0);
    std::copy(fnt.charMap.begin(), fnt.charMap.end(), out.begin());

    uint32_t cursor = static_cast<uint32_t>(recordsStart);
    std::vector<uint16_t> offsets(fnt.glyphs.size());

    for (size_t i = 0; i < fnt.glyphs.size(); ++i)
    {
        const FntGlyph &g = fnt.glyphs[i];
        if (g.width == 0)
            throw std::runtime_error("FNT glyph width cannot be zero at index " + std::to_string(i));
        if ((g.pixels.size() % g.width) != 0)
            throw std::runtime_error("FNT glyph payload size is not divisible by width at index " + std::to_string(i));

        if (cursor > 0xFFFFu)
            throw std::runtime_error("FNT glyph offset exceeds 16-bit range");
        offsets[i] = static_cast<uint16_t>(cursor);

        out.push_back(g.width);
        out.push_back(g.leadingRows);
        out.insert(out.end(), g.pixels.begin(), g.pixels.end());
        out.push_back(0xff);
        cursor = static_cast<uint32_t>(out.size());
    }

    for (size_t i = 0; i < offsets.size(); ++i)
        writeLE16Ptr(out.data() + tableStart + i * 2, offsets[i]);

    return out;
}

static void writeBinaryFile(const std::string &path, std::span<const uint8_t> data)
{
    std::ofstream out(path, std::ios::binary);
    if (!out)
        throw std::runtime_error("Failed to write file: " + path);
    out.exceptions(std::ios::badbit | std::ios::failbit);
    if (!data.empty())
        out.write(reinterpret_cast<const char *>(data.data()), static_cast<std::streamsize>(data.size()));
    out.close();
}

static void writeBmpGray24(const std::string &path,
                           int width,
                           int height,
                           const std::vector<uint8_t> &pixels)
{
    if (width <= 0 || height <= 0)
        throw std::runtime_error("Invalid BMP dimensions");
    if (pixels.size() != static_cast<size_t>(width) * static_cast<size_t>(height))
        throw std::runtime_error("BMP pixel payload size mismatch");

    const uint32_t rowStride = static_cast<uint32_t>((width * 3 + 3) & ~3);
    const uint32_t pixelBytes = rowStride * static_cast<uint32_t>(height);
    const uint32_t fileSize = 54 + pixelBytes;
    std::vector<uint8_t> out(fileSize, 0);

    out[0] = 'B';
    out[1] = 'M';
    writeLE32Ptr(out.data() + 2, fileSize);
    writeLE32Ptr(out.data() + 10, 54);
    writeLE32Ptr(out.data() + 14, 40);
    writeLE32Ptr(out.data() + 18, static_cast<uint32_t>(width));
    writeLE32Ptr(out.data() + 22, static_cast<uint32_t>(height));
    writeLE16Ptr(out.data() + 26, 1);
    writeLE16Ptr(out.data() + 28, 24);
    writeLE32Ptr(out.data() + 34, pixelBytes);

    uint8_t *dst = out.data() + 54;
    for (int y = 0; y < height; ++y)
    {
        const int srcY = height - 1 - y;
        uint8_t *row = dst + static_cast<size_t>(y) * rowStride;
        for (int x = 0; x < width; ++x)
        {
            const uint8_t v = pixels[static_cast<size_t>(srcY) * static_cast<size_t>(width) + static_cast<size_t>(x)];
            row[static_cast<size_t>(x) * 3 + 0] = v;
            row[static_cast<size_t>(x) * 3 + 1] = v;
            row[static_cast<size_t>(x) * 3 + 2] = v;
        }
    }

    writeBinaryFile(path, out);
}

static std::vector<uint8_t> readBmpGray(const std::string &path, int &width, int &height)
{
    const std::vector<uint8_t> b = readBinaryRequired(path);
    if (b.size() < 54 || b[0] != 'B' || b[1] != 'M')
        throw std::runtime_error("Unsupported BMP (missing BM header): " + path);

    const uint32_t pixelOff = readLE32Ptr(b.data() + 10);
    const uint32_t dibSize = readLE32Ptr(b.data() + 14);
    if (dibSize < 40 || b.size() < 14 + dibSize)
        throw std::runtime_error("Unsupported BMP DIB header: " + path);

    const int32_t w = static_cast<int32_t>(readLE32Ptr(b.data() + 18));
    const int32_t hSigned = static_cast<int32_t>(readLE32Ptr(b.data() + 22));
    const uint16_t planes = readLE16(b.data() + 26);
    const uint16_t bpp = readLE16(b.data() + 28);
    const uint32_t compression = readLE32Ptr(b.data() + 30);
    if (planes != 1 || compression != 0 || (bpp != 24 && bpp != 32))
        throw std::runtime_error("Only uncompressed 24-bit/32-bit BMP is supported: " + path);
    if (w <= 0 || hSigned == 0)
        throw std::runtime_error("Invalid BMP dimensions: " + path);

    width = static_cast<int>(w);
    height = static_cast<int>(hSigned > 0 ? hSigned : -hSigned);

    const uint32_t rowStride = (bpp == 24)
                                   ? static_cast<uint32_t>((width * 3 + 3) & ~3)
                                   : static_cast<uint32_t>(width * 4);
    const uint64_t required = static_cast<uint64_t>(pixelOff) + static_cast<uint64_t>(rowStride) * static_cast<uint64_t>(height);
    if (required > b.size())
        throw std::runtime_error("BMP pixel data truncated: " + path);

    std::vector<uint8_t> out(static_cast<size_t>(width) * static_cast<size_t>(height));
    for (int y = 0; y < height; ++y)
    {
        const int srcY = (hSigned > 0) ? (height - 1 - y) : y;
        const uint8_t *row = b.data() + pixelOff + static_cast<size_t>(srcY) * rowStride;
        for (int x = 0; x < width; ++x)
        {
            const size_t p = static_cast<size_t>(x) * (bpp / 8);
            const uint8_t bb = row[p + 0];
            const uint8_t gg = row[p + 1];
            const uint8_t rr = row[p + 2];
            out[static_cast<size_t>(y) * static_cast<size_t>(width) + static_cast<size_t>(x)] =
                static_cast<uint8_t>((static_cast<uint16_t>(rr) + static_cast<uint16_t>(gg) + static_cast<uint16_t>(bb)) / 3);
        }
    }

    return out;
}

static std::vector<std::string> splitComma(const std::string &line)
{
    std::vector<std::string> out;
    std::string current;
    for (char c : line)
    {
        if (c == ',')
        {
            out.push_back(current);
            current.clear();
        }
        else
        {
            current.push_back(c);
        }
    }
    out.push_back(current);
    return out;
}

static void fntListCommand(int argc, char **argv)
{
    std::string fntPath;
    for (int i = 2; i < argc; ++i)
    {
        const std::string arg = argv[i];
        if (arg == "--fnt")
        {
            if (i + 1 >= argc)
                throw std::runtime_error("Missing value for --fnt");
            fntPath = argv[++i];
        }
        else throw std::runtime_error("Unknown font option: " + arg);
    }
    if (fntPath.empty())
        throw std::runtime_error("fnt-list requires --fnt");

    const std::vector<uint8_t> raw = readBinaryRequired(fntPath);
    const FntFile fnt = parseGroovieFnt(fntPath);

    std::vector<std::vector<uint8_t>> glyphToChars(fnt.glyphs.size());
    for (int c = 0; c < 128; ++c)
    {
        const uint8_t idx = fnt.charMap[static_cast<size_t>(c)];
        if (idx < glyphToChars.size())
            glyphToChars[idx].push_back(static_cast<uint8_t>(c));
    }

    std::cout << "FNT: " << fntPath << "\n";
    std::cout << "File size: " << raw.size() << " bytes\n";
    std::cout << "Character map bytes: 128\n";
    std::cout << "Glyph count: " << fnt.glyphs.size() << "\n\n";
    std::cout << "Glyph records:\n";
    for (size_t i = 0; i < fnt.glyphs.size(); ++i)
    {
        const FntGlyph &g = fnt.glyphs[i];
        const size_t h = g.pixels.size() / g.width;
        std::cout << "  [" << i << "] width=" << static_cast<int>(g.width)
                  << " height=" << h
                  << " leading-rows=" << static_cast<int>(g.leadingRows)
                  << " chars=";
        if (glyphToChars[i].empty())
        {
            std::cout << "(none)";
        }
        else
        {
            for (size_t k = 0; k < glyphToChars[i].size(); ++k)
            {
                if (k)
                    std::cout << ' ';
                std::cout << asciiDescribe(glyphToChars[i][k]);
            }
        }
        std::cout << "\n";
    }
}

static void fntExtractCommand(int argc, char **argv)
{
    std::string fntPath;
    std::string outDir;
    for (int i = 2; i < argc; ++i)
    {
        const std::string arg = argv[i];
        if (arg == "--fnt")
        {
            if (i + 1 >= argc)
                throw std::runtime_error("Missing value for --fnt");
            fntPath = argv[++i];
        }
        else if (arg == "--out-dir")
        {
            if (i + 1 >= argc)
                throw std::runtime_error("Missing value for --out-dir");
            outDir = argv[++i];
        }
        else throw std::runtime_error("Unknown font option: " + arg);
    }
    if (fntPath.empty() || outDir.empty())
        throw std::runtime_error("fnt-extract requires --fnt and --out-dir");

    const FntFile fnt = parseGroovieFnt(fntPath);
    fs::create_directories(outDir);

    const fs::path charMapPath = fs::path(outDir) / "charmap.bin";
    writeBinaryFile(charMapPath.string(), std::vector<uint8_t>(fnt.charMap.begin(), fnt.charMap.end()));

    std::ofstream csv((fs::path(outDir) / "glyphs.csv").string(), std::ios::binary);
    if (!csv)
        throw std::runtime_error("Failed to create glyphs.csv");
    csv << "index,width,leading_rows,terminator,height,file\n";

    for (size_t i = 0; i < fnt.glyphs.size(); ++i)
    {
        const FntGlyph &g = fnt.glyphs[i];
        const int w = static_cast<int>(g.width);
        const int h = static_cast<int>(g.pixels.size() / g.width);

        std::ostringstream name;
        name << "glyph_";
        if (i < 10)
            name << '0';
        name << i << ".bmp";
        const fs::path bmpPath = fs::path(outDir) / name.str();
        writeBmpGray24(bmpPath.string(), w, h, g.pixels);

        csv << i << ','
            << w << ','
            << static_cast<int>(g.leadingRows) << ",255,"
            << h << ','
            << name.str() << "\n";
    }

    std::cout << "Extracted glyph bitmaps: " << fnt.glyphs.size() << "\n";
    std::cout << "Output directory: " << outDir << "\n";
}

static void fntPackCommand(int argc, char **argv)
{
    std::string inputDir;
    std::string outputPath;
    std::string charMapPath;
    std::string glyphsPath;

    for (int i = 2; i < argc; ++i)
    {
        const std::string arg = argv[i];
        if (arg == "--input-dir")
        {
            if (i + 1 >= argc)
                throw std::runtime_error("Missing value for --input-dir");
            inputDir = argv[++i];
        }
        else if (arg == "--output")
        {
            if (i + 1 >= argc)
                throw std::runtime_error("Missing value for --output");
            outputPath = argv[++i];
        }
        else if (arg == "--charmap")
        {
            if (i + 1 >= argc)
                throw std::runtime_error("Missing value for --charmap");
            charMapPath = argv[++i];
        }
        else if (arg == "--glyphs")
        {
            if (i + 1 >= argc)
                throw std::runtime_error("Missing value for --glyphs");
            glyphsPath = argv[++i];
        }
        else throw std::runtime_error("Unknown font option: " + arg);
    }

    if (inputDir.empty() || outputPath.empty())
        throw std::runtime_error("fnt-pack requires --input-dir and --output");

    if (charMapPath.empty())
        charMapPath = (fs::path(inputDir) / "charmap.bin").string();
    if (glyphsPath.empty())
        glyphsPath = (fs::path(inputDir) / "glyphs.csv").string();

    const std::vector<uint8_t> charMapData = readBinaryRequired(charMapPath);
    if (charMapData.size() != 128)
        throw std::runtime_error("charmap.bin must be exactly 128 bytes");

    FntFile fnt;
    std::copy(charMapData.begin(), charMapData.end(), fnt.charMap.begin());

    std::ifstream csv(glyphsPath, std::ios::binary);
    if (!csv)
        throw std::runtime_error("Failed to open glyphs CSV: " + glyphsPath);

    std::string line;
    if (!std::getline(csv, line))
        throw std::runtime_error("glyphs CSV is empty");
    const bool legacyLayout = line.starts_with("index,width,meta1,meta2,");

    while (std::getline(csv, line))
    {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty())
            continue;
        const auto fields = splitComma(line);
        if (fields.size() < 6)
            throw std::runtime_error("Invalid glyphs CSV line: " + line);

        int index = -1;
        int widthField = 0;
        int meta1 = 0;
        int meta2 = 0;
        int heightField = 0;
        if (!parseInt(fields[0], index) || !parseInt(fields[1], widthField) ||
            !parseInt(fields[2], meta1) || !parseInt(fields[3], meta2) || !parseInt(fields[4], heightField))
            throw std::runtime_error("Invalid numeric fields in glyphs CSV line: " + line);

        if (index != static_cast<int>(fnt.glyphs.size()))
            throw std::runtime_error("glyphs CSV indices must be contiguous from 0");
        if (meta1 < 0 || meta1 > 255 || meta2 < 0 || meta2 > 255)
            throw std::runtime_error("glyph metadata must be in [0,255]");

        const fs::path bmpPath = fs::path(inputDir) / fields[5];
        int w = 0;
        int h = 0;
        std::vector<uint8_t> pixels = readBmpGray(bmpPath.string(), w, h);
        if (w <= 0 || w > 255 || h <= 0)
            throw std::runtime_error("Glyph bitmap width must be 1..255 and height positive: " + bmpPath.string());
        if (widthField > 0 && widthField != w)
            throw std::runtime_error("Glyph width mismatch between CSV and BMP: " + bmpPath.string());
        if (heightField > 0 && heightField != h)
            throw std::runtime_error("Glyph height mismatch between CSV and BMP: " + bmpPath.string());

        FntGlyph g;
        g.width = static_cast<uint8_t>(w);
        g.leadingRows = static_cast<uint8_t>(meta1);
        if (legacyLayout) {
            // Old exports stored pixel zero in meta2 and the FF marker in the BMP.
            if (pixels.back() != 0xff) throw std::runtime_error("Missing legacy glyph terminator");
            std::move_backward(pixels.begin(), pixels.end() - 1, pixels.end());
            pixels.front() = static_cast<uint8_t>(meta2);
        } else if (meta2 != 255) throw std::runtime_error("Glyph terminator must be 255");
        g.pixels = std::move(pixels);
        fnt.glyphs.push_back(std::move(g));
    }

    if (fnt.glyphs.empty())
        throw std::runtime_error("No glyphs found in glyphs.csv");

    uint8_t maxIndex = 0;
    for (uint8_t v : fnt.charMap)
        if (v > maxIndex)
            maxIndex = v;
    if (static_cast<size_t>(maxIndex) >= fnt.glyphs.size())
        throw std::runtime_error("Character map references glyph index beyond CSV entries");

    writeBinaryFile(outputPath, buildGroovieFntBytes(fnt));
    std::cout << "Packed FNT: " << outputPath << "\n";
    std::cout << "Glyphs: " << fnt.glyphs.size() << "\n";
}

static void archivePackCommand(int argc, char **argv)
{
    std::string rlPath;
    std::string gjdPath;
    std::string inputDir;
    std::string manifestPath;
    bool macT7gData = false;
    std::vector<std::string> files;

    for (int i = 2; i < argc; ++i)
    {
        const std::string arg = argv[i];
        auto needValue = [&](const char *name) -> const char * {
            if (i + 1 >= argc)
                throw std::runtime_error(std::string("Missing value for ") + name);
            return argv[++i];
        };

        if (arg == "--rl")
            rlPath = needValue("--rl");
        else if (arg == "--gjd")
            gjdPath = needValue("--gjd");
        else if (arg == "--input-dir")
            inputDir = needValue("--input-dir");
        else if (arg == "--manifest")
            manifestPath = needValue("--manifest");
        else if (arg == "--mac-t7gdata")
            macT7gData = true;
        else if (arg.starts_with("-"))
            throw std::runtime_error("Unknown archive-pack option: " + arg);
        else
            files.push_back(arg);
    }

    if (rlPath.empty() || gjdPath.empty())
        throw std::runtime_error("archive-pack requires --rl and --gjd");

    if (manifestPath.empty() && !inputDir.empty() &&
        fs::exists(fs::path(inputDir) / "_archive-order.txt"))
        manifestPath = (fs::path(inputDir) / "_archive-order.txt").string();

    std::vector<std::pair<std::string, std::string>> sources; // RL name, input path
    if (!manifestPath.empty()) {
        if (!files.empty()) throw std::runtime_error("Archive manifest cannot be mixed with explicit files");
        std::ifstream manifest(manifestPath);
        std::string schema, name, file;
        std::getline(manifest, schema);
        if (!schema.empty() && schema.back() == '\r') schema.pop_back();
        if (!manifest || (schema != "grooviev1.archive/1" && schema != "grooviev1.archive/mac-t7gdata/1"))
            throw std::runtime_error("Invalid archive manifest header");
        if (schema == "grooviev1.archive/mac-t7gdata/1") macT7gData = true;
        while (manifest >> std::quoted(name)) {
            if (!(manifest >> std::quoted(file)) || file.empty() || fs::path(file).filename().string() != file ||
                file == "." || file == ".." || file.find_first_of("/\\:") != std::string::npos)
                throw std::runtime_error("Invalid archive manifest input filename");
            checkedRlName(name);
            sources.emplace_back(name, (fs::path(manifestPath).parent_path() / file).string());
        }
        if (!manifest.eof()) throw std::runtime_error("Invalid archive manifest record");
    } else if (!inputDir.empty())
    {
        std::vector<std::string> discovered;
        for (const auto &entry : fs::directory_iterator(inputDir))
            if (entry.is_regular_file())
                discovered.push_back(entry.path().string());
        std::sort(discovered.begin(), discovered.end());
        files.insert(files.end(), discovered.begin(), discovered.end());
    }
    if (manifestPath.empty())
        for (const auto &file : files) sources.emplace_back(fs::path(file).filename().string(), file);
    if (sources.empty())
        throw std::runtime_error("archive-pack requires one or more input files");

    // Explicit order is the resource index order encoded in GRV references.
    // Validate the whole input set before truncating either output archive.
    if (fs::weakly_canonical(rlPath) == fs::weakly_canonical(gjdPath))
        throw std::runtime_error("RL and GJD output paths must differ");
    std::set<std::string> names;
    uint64_t total = 0;
    for (const auto &[name, file] : sources) {
        const auto path = fs::path(file);
        const auto key = checkedRlName(name);
        if (!names.insert(key).second && manifestPath.empty())
            throw std::runtime_error("Duplicate RL resource name: " + name);
        if (fs::weakly_canonical(path) == fs::weakly_canonical(rlPath) ||
            fs::weakly_canonical(path) == fs::weakly_canonical(gjdPath))
            throw std::runtime_error("Archive output would overwrite an input: " + file);
        total += fs::file_size(path);
        if (macT7gData) ++total; // FF is outside the RL-indexed length.
        if (total > std::numeric_limits<uint32_t>::max())
            throw std::runtime_error("GJD exceeds 32-bit offset/length range");
    }

    std::ofstream rlOut(rlPath, std::ios::binary);
    std::ofstream gjdOut(gjdPath, std::ios::binary);
    if (!rlOut)
        throw std::runtime_error("Failed to open RL output: " + rlPath);
    if (!gjdOut)
        throw std::runtime_error("Failed to open GJD output: " + gjdPath);
    rlOut.exceptions(std::ios::badbit | std::ios::failbit);
    gjdOut.exceptions(std::ios::badbit | std::ios::failbit);

    uint32_t offset = 0;
    for (const auto &[name, file] : sources)
    {
        std::array<char, 12> nameField{};
        std::copy(name.begin(), name.end(), nameField.begin());

        const std::vector<uint8_t> data = readBinaryFile(file);
        const uint32_t length = static_cast<uint32_t>(data.size());

        rlOut.write(nameField.data(), static_cast<std::streamsize>(nameField.size()));
        std::array<uint8_t, 8> range{};
        writeLE32Ptr(range.data(), offset);
        writeLE32Ptr(range.data() + 4, length);
        rlOut.write(reinterpret_cast<const char *>(range.data()), range.size());

        if (!data.empty())
            gjdOut.write(reinterpret_cast<const char *>(data.data()), static_cast<std::streamsize>(data.size()));
        offset += length;
        if (macT7gData) {
            gjdOut.put(static_cast<char>(0xff));
            ++offset;
        }
    }
    rlOut.close();
    gjdOut.close();

    std::cout << "Packed RL: " << rlPath << "\n";
    std::cout << "Packed GJD: " << gjdPath << "\n";
    std::cout << "Entries: " << sources.size() << "\n";
}

static void archiveListCommand(int argc, char **argv)
{
    std::string rlPath;
    std::string gjdPath;
    bool macbinary = false;
    for (int i = 2; i < argc; ++i)
    {
        const std::string arg = argv[i];
        if (arg == "--rl")
        {
            if (i + 1 >= argc)
                throw std::runtime_error("Missing value for --rl");
            rlPath = argv[++i];
        }
        else if (arg == "--gjd")
        {
            if (i + 1 >= argc)
                throw std::runtime_error("Missing value for --gjd");
            gjdPath = argv[++i];
        }
        else if (arg == "--macbinary") macbinary = true;
        else throw std::runtime_error("Unknown archive-list option: " + arg);
    }
    if (rlPath.empty())
        throw std::runtime_error("archive-list requires --rl");
    if (gjdPath.empty())
        gjdPath = defaultGjdPathFromRl(rlPath);

    const auto entries = readArchiveIndex(rlPath);
    const auto gjd = readArchivePayload(gjdPath, macbinary);
    std::cout << "RL: " << rlPath << "\nGJD: " << gjdPath << "\nEntries:\n";
    for (size_t i = 0; i < entries.size(); ++i)
    {
        const auto &entry = entries[i];
        std::cout << "  index=" << i << ' ' << entry.filename << " offset=" << entry.offset
                  << " length=" << entry.length
                  << (archiveEntryInRange(entry, gjd.size()) ? "" : " [OUT-OF-RANGE]") << '\n';
    }
}

static void archiveUnpackCommand(int argc, char **argv)
{
    std::string rlPath;
    std::string gjdPath;
    std::string outDir;
    bool macbinary = false;
    bool macT7gData = false;
    for (int i = 2; i < argc; ++i)
    {
        const std::string arg = argv[i];
        if (arg == "--rl")
        {
            if (i + 1 >= argc)
                throw std::runtime_error("Missing value for --rl");
            rlPath = argv[++i];
        }
        else if (arg == "--gjd")
        {
            if (i + 1 >= argc)
                throw std::runtime_error("Missing value for --gjd");
            gjdPath = argv[++i];
        }
        else if (arg == "--out-dir")
        {
            if (i + 1 >= argc)
                throw std::runtime_error("Missing value for --out-dir");
            outDir = argv[++i];
        }
        else if (arg == "--macbinary") macbinary = true;
        else if (arg == "--mac-t7gdata") macT7gData = true;
        else throw std::runtime_error("Unknown archive-unpack option: " + arg);
    }
    if (rlPath.empty() || outDir.empty())
        throw std::runtime_error("archive-unpack requires --rl and --out-dir");
    if (gjdPath.empty())
        gjdPath = defaultGjdPathFromRl(rlPath);

    const auto entries = readArchiveIndex(rlPath);
    const auto data = readArchivePayload(gjdPath, macbinary);
    std::map<std::string, size_t> names;
    size_t next = 0;
    for (const auto &entry : entries) {
        ++names[checkedRlName(entry.filename)];
        if (!archiveEntryInRange(entry, data.size()))
            throw std::runtime_error("RL entry extends beyond GJD: " + entry.filename);
        if (macT7gData) {
            const size_t end = entry.offset + entry.length;
            if (entry.offset != next || end == data.size() || data[end] != 0xff)
                throw std::runtime_error("Mac T7GData requires contiguous RL spans with FF separators");
            next = end + 1;
        }
    }
    if (macT7gData && next != data.size())
        throw std::runtime_error("Unindexed Mac T7GData bytes");

    // Reserve original filenames before generating names for duplicate entries.
    std::set<std::string> extractionNames;
    for (const auto &[name, count] : names)
        if (count == 1)
            extractionNames.insert(name);
    if (fs::exists(outDir)) throw std::runtime_error("Extraction directory already exists: " + outDir);
    fs::create_directories(outDir);
    std::ofstream manifest(fs::path(outDir) / "_archive-order.txt", std::ios::binary);
    manifest.exceptions(std::ios::badbit | std::ios::failbit);
    manifest << (macT7gData ? "grooviev1.archive/mac-t7gdata/1\n" : "grooviev1.archive/1\n");
    for (size_t i = 0; i < entries.size(); ++i)
    {
        const auto &[name, offset, length] = entries[i];
        // Duplicate names are legal retail RL entries. Keep one file per index
        // and preserve their original names through the archive manifest.
        std::string file = name;
        if (names.at(checkedRlName(name)) > 1) {
            const auto index = std::to_string(i);
            file = "index" + std::string(index.size() < 5 ? 5 - index.size() : 0, '0') + index + "_" + name;
            auto key = file;
            std::transform(key.begin(), key.end(), key.begin(), [](unsigned char c) { return char(std::tolower(c)); });
            while (!extractionNames.insert(key).second) {
                file = "_" + file;
                key = "_" + key;
            }
        }
        const fs::path outPath = fs::path(outDir) / file;
        writeBinaryFile(outPath.string(), std::span(data).subspan(offset, length));
        manifest << std::quoted(name) << ' ' << std::quoted(file) << '\n';
    }
    manifest.close();

    std::cout << "Unpacked entries: " << entries.size() << "\n";
    std::cout << "Output directory: " << outDir << "\n";
}

static void decodeStill0x20(const std::vector<uint8_t> &data,
                            std::vector<RGB> &palette,
                            std::vector<uint8_t> &frame,
                            int width,
                            int height)
{
    if (data.size() < 6 + 768)
        throw std::runtime_error("Validation: truncated 0x20 chunk");

    const int tilesX = readLE16(data.data() + 0);
    const int tilesY = readLE16(data.data() + 2);
    const int w = tilesX * 4;
    const int h = tilesY * 4;
    if (w != width || h != height)
        throw std::runtime_error("Validation: 0x20 dimensions mismatch");
    if (readLE16(data.data() + 4) != 8 || data.size() != 774u + size_t(tilesX) * tilesY * 4)
        throw std::runtime_error("Validation: invalid still depth or payload size");

    palette.resize(256);
    frame.resize(size_t(width) * height);
    if (!getBitmapDataChecked(data, palette, {}, frame))
        throw std::runtime_error("Validation: invalid 0x20 chunk");
}

// Choose between retaining a tile, updating it with two colours, and sending
// all sixteen indices. Their worst-case costs (1, 4, 17) also cover runs.
static void fitDeltaToBudget(const std::vector<uint8_t> &previous, std::vector<uint8_t> &target,
                             const std::vector<RGB> &palette, int width, int height,
                             size_t paletteBytes)
{
    std::vector<uint8_t> twoColor;
    std::vector<RGB> decodedPalette;
    decodeStill0x20(encodeStill0x20(target, palette, width, height),
                    decodedPalette, twoColor, width, height);

    struct Tile {
        size_t offset;
        int retainError = 0;
        int twoColorError = 0;

        int cost(int penalty) const {
            const int retain = retainError + penalty;
            const int reduced = twoColorError + 4 * penalty;
            const int exact = 17 * penalty;
            if (retain <= reduced && retain <= exact) return 1;
            return reduced <= exact ? 4 : 17;
        }
    };
    auto squaredError = [](RGB a, RGB b) {
        const int r = a.r - b.r, g = a.g - b.g, blue = a.b - b.b;
        return r*r + g*g + blue*blue;
    };
    std::vector<Tile> tiles;
    tiles.reserve(target.size() / 16);
    for (int y = 0; y < height; y += 4)
        for (int x = 0; x < width; x += 4) {
            Tile tile{size_t(y) * width + x};
            for (int row = 0; row < 4; ++row)
                for (int col = 0; col < 4; ++col) {
                    const size_t p = tile.offset + row * width + col;
                    tile.retainError += squaredError(palette[target[p]], palette[previous[p]]);
                    tile.twoColorError += squaredError(palette[target[p]], palette[twoColor[p]]);
                }
            tiles.push_back(tile);
        }

    // Increasing the per-byte penalty can only lower the selected tile cost.
    int low = 0, high = 16 * 3 * 255 * 255 + 1;
    while (low < high) {
        const int penalty = low + (high - low) / 2;
        size_t bytes = paletteBytes + height / 4; // includes every row terminator
        for (const Tile &tile : tiles) bytes += tile.cost(penalty);
        if (bytes > kDosDeltaBudget) low = penalty + 1;
        else high = penalty;
    }
    for (const Tile &tile : tiles) {
        const int cost = tile.cost(low);
        if (cost == 17) continue;
        const auto &source = cost == 1 ? previous : twoColor;
        for (int row = 0; row < 4; ++row) {
            const size_t p = tile.offset + row * width;
            std::copy_n(source.data() + p, 4, target.data() + p);
        }
    }
}

static void applyDelta0x25(const std::vector<uint8_t> &data,
                           std::vector<RGB> &palette,
                           std::vector<uint8_t> &frame,
                           int width, int height,
                           bool requireFinalRowAdvance = false)
{
    if (!decodeIndexedVdxDelta(data, palette, frame, width, height, requireFinalRowAdvance))
        throw std::runtime_error("Validation: invalid 0x25 delta or row advance");
}

static void validateVisualBlocks(const std::vector<Block> &visualBlocks,
                                 const std::vector<std::vector<uint8_t>> &expectedIndexed,
                                 int width,
                                 int height)
{
    std::vector<RGB> palette(256);
    std::vector<uint8_t> frame;
    std::vector<std::vector<uint8_t>> decoded;
    decoded.reserve(expectedIndexed.size());

    for (const auto &b : visualBlocks)
    {
        if (b.type == 0x20)
        {
            decodeStill0x20(b.data, palette, frame, width, height);
            decoded.push_back(frame);
        }
        else if (b.type == 0x25)
        {
            if (frame.empty())
                throw std::runtime_error("Validation: 0x25 before 0x20");
            applyDelta0x25(b.data, palette, frame, width, height, true);
            decoded.push_back(frame);
        }
        else if (b.type == 0x00)
        {
            if (frame.empty())
                throw std::runtime_error("Validation: 0x00 before 0x20");
            decoded.push_back(frame);
        }
    }

    if (decoded.size() != expectedIndexed.size())
        throw std::runtime_error("Validation: decoded frame count mismatch");

    size_t badFrames = 0;
    size_t badPixels = 0;
    for (size_t i = 0; i < decoded.size(); ++i)
    {
        size_t diff = 0;
        for (size_t p = 0; p < decoded[i].size(); ++p)
            if (decoded[i][p] != expectedIndexed[i][p])
                ++diff;

        if (diff > 0)
        {
            ++badFrames;
            badPixels += diff;
            std::cerr << "Validation mismatch frame " << i << ": " << diff << " indexed pixels differ\n";
        }
    }

    if (badFrames > 0)
        throw std::runtime_error("Validation failed: " + std::to_string(badFrames) + " frame(s), " + std::to_string(badPixels) + " pixel(s) differ");
}

#include "indexed_commands.h"
#include "ttf_font.h"

static void previewMidi(std::span<const uint8_t> midi)
{
    // Only a generated numeric suffix reaches the shell, never an archive name.
    const auto dir = "groovie-midi-" + std::to_string(std::random_device{}());
    if (!fs::create_directory(dir))
        throw std::runtime_error("Cannot create MIDI preview directory");
    const auto file = dir + "/preview.mid";
    struct Cleanup {
        const std::string &file, &dir;
        ~Cleanup() {
            std::error_code ec;
            fs::remove(file, ec);
            fs::remove(dir, ec);
        }
    } cleanup{file, dir};
    writeBinaryFile(file, midi);
    if (std::system(("timidity " + file).c_str()) != 0)
        throw std::runtime_error("MIDI preview failed. Configure TiMidity++ and put timidity on PATH.");
}

static void xmiCommand(const std::vector<std::string> &args)
{
    const char *usage = "Usage: grooviev1 xmi SONG [extract|play [N] | list | all]";
    if (args.size() < 3 || args.size() > 5) throw std::runtime_error(usage);
    const auto action = args.size() > 3 ? cli::musicAction(args[3]) : std::string_view("extract");
    const bool single = action == "extract" || action == "play";
    if (!single && (args.size() != 4 || (action != "list" && action != "all")))
        throw std::runtime_error(usage);
    size_t index = 0;
    if (args.size() == 5) {
        const auto &s = args[4];
        const auto end = s.data() + s.size();
        const auto result = std::from_chars(s.data(), end, index);
        if (result.ec != std::errc{} || result.ptr != end)
            throw std::runtime_error("Expected a zero-based XMI sequence number");
    }

    const auto key = checkedRlName(args[2]);
    const fs::path root = !fs::exists("XMI.RL") && !fs::exists("SCRIPT.GRV") &&
        fs::is_directory("T7G") ? "T7G" : ".";
    const auto entries = parseRLFile(root / "XMI.RL");
    if (!entries) throw std::runtime_error(entries.error());
    for (const auto &entry : *entries) {
        const auto name = entry.filename.substr(0, entry.filename.find('.'));
        if (name.empty() || checkedRlName(name) != key) continue;
        const auto archive = readBinaryRequired((root / "XMI.GJD").string());
        if (!archiveEntryInRange(entry, archive.size()))
            throw std::runtime_error("Invalid XMI.GJD range for " + name);
        const auto xmi = std::span(archive).subspan(entry.offset, entry.length);
        if (action == "list") {
            for (const auto &seq : xmi2mid::sequence_infos(xmi))
                std::cout << seq.index << ": EVNT=" << seq.event_size << " bytes, TIMB="
                          << seq.has_timb << ", RBRN=" << seq.has_rbrn << '\n';
        } else if (action == "play") {
            previewMidi(xmi2mid::convert(xmi, index));
        } else {
            const auto save = [](const std::string &path, std::span<const uint8_t> midi) {
                writeBinaryFile(path, midi);
                std::cout << "Wrote " << path << '\n';
            };
            if (single) save(name + ".mid", xmi2mid::convert(xmi, index));
            else {
                size_t n = 0;
                for (const auto &midi : xmi2mid::convert_all(xmi)) {
                    save(name + (n < 10 ? "_0" : "_") + std::to_string(n) + ".mid", midi);
                    ++n;
                }
            }
        }
        return;
    }
    throw std::runtime_error("Song not found in XMI.RL: " + args[2]);
}

int main(int argc, char **argv)
{
    try
    {
#ifdef _WIN32
        if (argc == 1) return RunToolsWindow();
#endif
        // Normalize only names; consume values verbatim, including paths that
        // happen to resemble flags. Owned strings keep argv valid for dispatch.
        std::vector<std::string> arguments(argv, argv + argc);
        // Preserve leading -c (compress) in implicit encode invocations.
        if (argc > 1 && !(argc > 3 && cli::matches(arguments[1], "c", "compress")))
            arguments[1] = cli::groovieCommand(arguments[1]);
        if (argc > 1 && (arguments[1] == "cursor" || arguments[1] == "png" ||
                         arguments[1] == "rl" || arguments[1] == "gjd" ||
                         arguments[1] == "vdx" || arguments[1] == "xmi")) {
            if (std::any_of(arguments.begin() + 2, arguments.end(), cli::isHelp)) printUsage();
            else if (arguments[1] == "xmi") xmiCommand(arguments);
            else runAssetCommand(arguments);
            return 0;
        }
        const int firstOption = argc > 1 && cli::isGroovieCommand(arguments[1]) ? 2 : 1;
        for (int i = firstOption; i < argc; ++i)
        {
            for (const auto &option : cli::groovieOptions)
            {
                if (!cli::matches(arguments[i], option.shortName, option.longName)) continue;
                arguments[i] = option.canonical;
                if (option.takesValue && i + 1 < argc) ++i;
                break;
            }
        }
        std::vector<char *> argumentPointers;
        argumentPointers.reserve(arguments.size() + 1);
        for (auto &argument : arguments) argumentPointers.push_back(argument.data());
        argumentPointers.push_back(nullptr);
        argv = argumentPointers.data();
        for (int i = 1; i < argc; ++i)
        {
            const std::string_view arg = argv[i];
            if (cli::isHelp(arg))
            { printUsage(); return 0; }
        }
        if (argc == 1) { printUsage(); return 0; }
        if (argc >= 2)
        {
            const std::string command = argv[1];
            if (command == "fnt-from-ttf") {
                fontFromTtf(argc, argv);
                return 0;
            }
            if (command == "grv-disassemble" || command == "grv-assemble") {
                if (argc < 4) throw std::runtime_error("GRV command requires input and output paths");
                const fs::path input = argv[2], output = argv[3];
                if (fs::exists(output)) throw std::runtime_error("GRV output already exists: " + output.string());
                if (command == "grv-assemble") {
                    if (argc != 4) throw std::runtime_error("Usage: grv-assemble INPUT.asm OUTPUT.grv");
                    const auto source = readBinaryFile(input.string());
                    const auto bytes = rebuildGrvAssembly(std::string_view(
                        reinterpret_cast<const char*>(source.data()), source.size()));
                    std::ofstream file(output, std::ios::binary);
                    if (!file || !file.write(reinterpret_cast<const char*>(bytes.data()), bytes.size()))
                        throw std::runtime_error("Cannot write " + output.string());
                } else {
                    GrvHotspotConvention convention = GrvHotspotConvention::Dos;
                    GrvResourceNames names;
                    bool raw = false;
                    for (int i=4; i<argc; ++i) {
                        const std::string option = argv[i];
                        if (option == "--resources" && i+1<argc) names=loadGrvResourceNames(argv[++i]);
                        else if (option == "--hotspots" && i+1<argc) {
                            const std::string value=argv[++i];
                            if (value != "dos" && value != "windows") throw std::runtime_error("--hotspots requires dos or windows");
                            convention=value=="dos"?GrvHotspotConvention::Dos:GrvHotspotConvention::Windows;
                        } else if (option == "--raw") raw=true;
                        else throw std::runtime_error("Unknown GRV option: " + option);
                    }
                    if (raw) {
                        const auto bytes=readBinaryFile(input.string());
                        if (bytes.size()>0x10000) throw std::runtime_error("GRV exceeds the 16-bit script address space");
                        std::ofstream file(output, std::ios::binary);
                        if (!file) throw std::runtime_error("Cannot write " + output.string());
                        file << "; Raw byte listing: no opcode interpretation\n";
                        for (size_t offset=0; offset<bytes.size(); offset+=16) {
                            file << std::uppercase << std::hex << std::setfill('0') << std::setw(4) << offset << "  ";
                            for (size_t j=offset; j<std::min(offset+16,bytes.size()); ++j)
                                file << std::setw(2) << static_cast<unsigned>(bytes[j]) << ' ';
                            file << " RAW\n";
                        }
                        if (!file) throw std::runtime_error("Cannot write " + output.string());
                    } else {
                        saveGrvAssembly(decodeGrv(input,names,convention),output);
                    }
                }
                std::cout << "Wrote " << output.string() << "\n";
                return 0;
            }
            if (command == "extract-indexed" || command == "encode-indexed") {
                if (argc != 4) throw std::runtime_error("Usage: extract-indexed INPUT.vdx OUTPUT_DIR | encode-indexed INPUT_DIR OUTPUT.vdx");
                if (command == "extract-indexed") extractIndexed(argv[2], argv[3]);
                else encodeIndexed(argv[2], argv[3]);
                return 0;
            }
            if (command == "archive-pack")
            {
                archivePackCommand(argc, argv);
                return 0;
            }
            if (command == "archive-list")
            {
                archiveListCommand(argc, argv);
                return 0;
            }
            if (command == "archive-unpack")
            {
                archiveUnpackCommand(argc, argv);
                return 0;
            }
            if (command == "fnt-list")
            {
                fntListCommand(argc, argv);
                return 0;
            }
            if (command == "fnt-extract")
            {
                fntExtractCommand(argc, argv);
                return 0;
            }
            if (command == "fnt-pack")
            {
                fntPackCommand(argc, argv);
                return 0;
            }
            if (command == "encode")
            {
                --argc;
                ++argv;
            }
        }

        Options opt;
        if (!parseOptions(argc, argv, opt))
        {
            printUsage();
            return 1;
        }

        std::vector<std::vector<uint8_t>> rgbFrames;
        rgbFrames.reserve(opt.framePaths.size());

        int width = 0;
        int height = 0;

        for (const auto &p : opt.framePaths)
        {
            int w = opt.width;
            int h = opt.height;
            std::vector<uint8_t> rgb;

            if (opt.rawInput)
            {
                rgb = loadRawRGB24(p, opt.width, opt.height);
            }
            else
            {
                rgb = loadImageMagickRGB24(p, opt, w, h);
            }

            if (opt.sizing == ImageSizing::Resize && opt.resizeWidth > 0 && opt.resizeHeight > 0)
            {
                rgb = resizeNearestRGB(rgb, w, h, opt.resizeWidth, opt.resizeHeight);
                w = opt.resizeWidth;
                h = opt.resizeHeight;
            }

            if (!isValidGroovieGeometry(w, h))
                throw std::runtime_error(
                    "VDX frames must be 640 pixels wide and 4..480 pixels high, divisible by 4: " + p);

            if (width == 0 || height == 0)
            {
                width = w;
                height = h;
            }

            if (w != width || h != height)
                throw std::runtime_error("Frame dimension mismatch: " + p);

            rgbFrames.push_back(std::move(rgb));
        }

        if (!isValidGroovieGeometry(width, height))
            throw std::runtime_error("Invalid output dimensions");

        std::vector<std::vector<uint8_t>> qualityFrames = rgbFrames;
        if (opt.lowerIntermediateQuality >= 0 && qualityFrames.size() >= 2)
        {
            for (size_t i = 0; i + 1 < qualityFrames.size(); ++i)
                applyQuality(qualityFrames[i], opt.lowerIntermediateQuality);
        }

        std::vector<RGB> workingPalette = opt.stablePalette ? buildSequencePalette(qualityFrames)
                                                            : buildPalette(qualityFrames[0]);

        std::vector<std::vector<uint8_t>> indexedFrames;
        indexedFrames.reserve(qualityFrames.size());

        std::vector<Block> visualBlocks;
        visualBlocks.reserve(qualityFrames.size());

        EncodeStats stats;

        const auto firstIndexed = rgbToIndexed(qualityFrames[0], workingPalette);
        visualBlocks.push_back(Block{0x20, encodeStill0x20(firstIndexed, workingPalette, width, height)});
        // RGB authoring is lossy: a still tile can hold only two indices.
        // Subsequent deltas must compare against what was actually displayed.
        std::vector<uint8_t> firstDisplayed;
        std::vector<RGB> firstPalette;
        decodeStill0x20(visualBlocks.back().data, firstPalette, firstDisplayed, width, height);
        const size_t reducedPixels = std::inner_product(firstIndexed.begin(), firstIndexed.end(),
            firstDisplayed.begin(), size_t{0}, std::plus<size_t>(), std::not_equal_to<uint8_t>());
        indexedFrames.push_back(std::move(firstDisplayed));

        size_t budgetedDeltas = 0;
        for (size_t i = 1; i < qualityFrames.size(); ++i)
        {
            std::vector<RGB> nextPalette = workingPalette;
            const std::vector<uint8_t> localPal = makeLocalPaletteSection(qualityFrames[i], nextPalette,
                opt.stablePalette ? 0 : opt.maxLocalPaletteUpdates, stats);
            auto curIndexed = rgbToIndexed(qualityFrames[i], nextPalette);
            const auto &previous = indexedFrames.back();
            if (opt.stablePalette) {
                for (size_t p = 0; p < curIndexed.size(); ++p) {
                    if (previous[p] == curIndexed[p]) continue;
                    auto error = [&](RGB c) {
                        const auto *src = qualityFrames[i].data() + 3 * p;
                        const int r = c.r - src[0], g = c.g - src[1], b = c.b - src[2];
                        return r*r + g*g + b*b;
                    };
                    // Keep the displayed shade at near-ties. Always compare to
                    // the current source so a gradual real change gets through.
                    const int oldError = error(nextPalette[previous[p]]);
                    if (oldError <= 3 * 8 * 8 && oldError <= error(nextPalette[curIndexed[p]]) + 32)
                        curIndexed[p] = previous[p];
                }
            }

            if (curIndexed == previous && localPal.size() == 2)
            {
                visualBlocks.push_back(Block{0x00, {}});
            }
            else
            {
                const auto priorStats = stats;
                auto delta = encodeDelta0x25WithLocalPalette(previous, curIndexed, width, height, localPal, stats);
                if (delta.size() > kDosDeltaBudget) {
                    fitDeltaToBudget(previous, curIndexed, nextPalette, width, height, localPal.size());
                    stats = priorStats;
                    delta = encodeDelta0x25WithLocalPalette(previous, curIndexed, width, height, localPal, stats);
                    if (delta.size() > kDosDeltaBudget)
                        throw std::runtime_error("RGB delta exceeds DOS chunk budget");
                    ++budgetedDeltas;
                }
                visualBlocks.push_back(Block{0x25, std::move(delta)});
            }

            indexedFrames.push_back(std::move(curIndexed));
            workingPalette = std::move(nextPalette);
        }

        // A 0x00 chunk leaves the framebuffer untouched but still traverses
        // the original players' per-frame pacing path. Keep these explicit:
        // they are useful for still-image diagnostics and avoid synthesizing
        // duplicate input frames merely to request a timed hold.
        for (size_t i = 0; i < opt.holdFrames; ++i)
        {
            indexedFrames.push_back(indexedFrames.back());
            visualBlocks.push_back(Block{0x00, {}});
        }

        if (opt.validate)
            validateVisualBlocks(visualBlocks, indexedFrames, width, height);

        std::vector<Block> finalBlocks;
        finalBlocks.reserve(visualBlocks.size() * 2);

        std::vector<uint8_t> audio;
        if (!opt.wavPath.empty())
        {
            const WavDecoded decoded = loadWav(opt.wavPath);
            audio = convertToU8Mono22050(decoded);
        }

        if (audio.empty())
        {
            finalBlocks = visualBlocks;
        }
        else
        {
            size_t audioOff = 0;
            for (size_t i = 0; i < visualBlocks.size(); ++i)
            {
                finalBlocks.push_back(visualBlocks[i]);
                const size_t target = ((i + 1) * audio.size()) / visualBlocks.size();
                while (audioOff < target)
                {
                    const size_t take = std::min(opt.audioChunkBytes, target - audioOff);
                    Block b;
                    b.type = 0x80;
                    b.data.insert(b.data.end(), audio.begin() + static_cast<std::ptrdiff_t>(audioOff),
                                  audio.begin() + static_cast<std::ptrdiff_t>(audioOff + take));
                    finalBlocks.push_back(std::move(b));
                    audioOff += take;
                }
            }
            while (audioOff < audio.size())
            {
                const size_t take = std::min(opt.audioChunkBytes, audio.size() - audioOff);
                Block b;
                b.type = 0x80;
                b.data.insert(b.data.end(), audio.begin() + static_cast<std::ptrdiff_t>(audioOff),
                              audio.begin() + static_cast<std::ptrdiff_t>(audioOff + take));
                finalBlocks.push_back(std::move(b));
                audioOff += take;
            }
        }

        writeVDX(opt.outputPath, opt.fps, finalBlocks, opt.compress, opt.lengthMask, opt.lengthBits);

        std::cout << "Encoded VDX: " << opt.outputPath << "\n";
        std::cout << "Frames: " << indexedFrames.size() << " (" << width << "x" << height << ")\n";
        std::cout << "First-still pixels reduced to fit two-color tiles: " << reducedPixels << "\n";
        std::cout << "Visual chunks: " << visualBlocks.size() << "\n";
        std::cout << "Deltas reduced to fit DOS chunk reads: " << budgetedDeltas << "\n";
        std::cout << "Total chunks: " << finalBlocks.size() << "\n";
        std::cout << "Stats: opMap=" << stats.opMap
                  << " op60=" << stats.op60
                  << " op61=" << stats.op61
                  << " opSkip=" << stats.opSkip
                  << " opSolidRun=" << stats.opSolidRun
                  << " opSolidSeq=" << stats.opSolidSeq
                  << " opGeneric=" << stats.opGeneric
                  << " localPalUpdates=" << stats.localPaletteUpdates << "\n";
        if (opt.validate)
            std::cout << "Validation: PASS\n";
        std::cout << "Chunk coding: " << (opt.compress ? "0x77 LZSS (--compress)" : "0x67 raw (default)") << "\n";
        if (!opt.wavPath.empty())
            std::cout << "Audio bytes (post-convert): " << audio.size() << "\n";
        if (width != 640 || height != 320)
            std::cout << "Note: DOS-canonical T7G content is typically 640x320. Use --dos-canonical if desired.\n";

        return 0;
    }
    catch (const std::exception &e)
    {
        std::cerr << "ERROR: " << e.what() << "\n";
        return 1;
    }
}
