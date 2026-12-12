// TTF authoring for the DOS SPHINX.FNT reader at V.EXE 1000:5523.
static std::array<uint8_t, 256> fontInk(const std::string &scene)
{
    std::vector<RGB> palette(255); // FF ends a glyph; it is never an ink index.
    if (scene.empty()) {
        // Grayscale entries from the retail sphinx.vdx menu palette.
        constexpr std::array<int, 21> gray{255,36,162,75,12,-1,53,125,202,92,22,
                                            140,67,180,30,84,116,43,99,155,132};
        for (size_t i = 0; i < gray.size(); ++i) {
            if (gray[i] < 0) continue;
            uint8_t v = static_cast<uint8_t>(gray[i]);
            palette[0xe2 + i] = {v,v,v};
        }
    } else {
        const auto bytes = readBinaryRequired(scene);
        if (bytes.size() < 8 || readLE16(bytes.data()) != 0x9267)
            throw std::runtime_error("Invalid palette VDX: " + scene);
        size_t pos = 8;
        while (true) {
            if (bytes.size() - pos < 8) throw std::runtime_error("Missing VDX still");
            const size_t size = readLE32At(bytes, pos + 2);
            if (size > bytes.size() - pos - 8) throw std::runtime_error("Truncated VDX chunk");
            if (bytes[pos] == 0x20) {
                auto payload = std::span(bytes).subspan(pos + 8, size);
                std::vector<uint8_t> decoded;
                if (bytes[pos + 1] == 0x77) {
                    decoded = lzssDecompressForValidation(payload, bytes[pos+6], bytes[pos+7]);
                    payload = decoded;
                }
                if (payload.size() < 774) throw std::runtime_error("Truncated VDX palette");
                for (size_t i = 0; i < palette.size(); ++i)
                    palette[i] = {payload[6+3*i], payload[7+3*i], payload[8+3*i]};
                break;
            }
            pos += 8 + size;
        }
    }
    std::array<uint8_t, 256> ink{};
    for (int level = 1; level <= 255; ++level)
        ink[level] = nearestPaletteIndex(palette, level, level, level);
    return ink;
}

static std::string magickFontArgument(const fs::path &font)
{
    const std::string path = fs::absolute(font).string();
#ifdef _WIN32
    return "\"" + path + "\"";
#else
    std::string quoted = "'";
    for (char c : path) quoted += c == '\'' ? "'\\''" : std::string(1, c);
    return quoted + "'";
#endif
}

static std::optional<FntFile> rasterizeFont(const fs::path &font, std::string_view chars,
                                             int size, const std::array<uint8_t, 256> &ink,
                                             int pixelScale)
{
    // Isolated canvases give every glyph the same baseline and avoid kerning.
    constexpr int cell = 160, origin = 48, baseline = 100;
    // -annotate operates on the current image list. Render each character in
    // its own parenthesized image stack to keep earlier images intact.
    std::ostringstream isolated;
    isolated << "magick -size 160x160 -density 72 -font " << magickFontArgument(font)
             << " -pointsize " << size << " -fill white";
    for (char c : chars)
        isolated << " \"(\" xc:black -annotate +" << origin << "+" << baseline << " " << c << " \")\"";
    isolated << " -depth 8 gray:-";
    const auto atlas = readMagick(isolated.str(), font);
    if (atlas.size() != chars.size() * cell * cell)
        throw std::runtime_error("ImageMagick did not produce the requested glyph masks");

    FntFile fnt;
    const int space = std::max(1, size / 3) * pixelScale;
    fnt.glyphs.push_back({static_cast<uint8_t>(space), 0, std::vector<uint8_t>(space)});
    std::vector<int> tops{cell};
    int highest = cell, lowest = 0;
    size_t bytes = 128 + 2 + 3 + space;
    for (size_t n = 0; n < chars.size(); ++n) {
        const auto *mask = atlas.data() + n * cell * cell;
        int left = cell, right = -1, top = cell, bottom = -1;
        for (int y = 0; y < cell; ++y)
            for (int x = 0; x < cell; ++x)
                if (pixelScale == 1 ? mask[y * cell + x] != 0 : mask[y * cell + x] >= 128) {
                    left = std::min(left, x); right = std::max(right, x);
                    top = std::min(top, y); bottom = std::max(bottom, y);
                }
        if (right < left) continue;
        if (left == 0 || right == cell-1 || top == 0 || bottom == cell-1)
            return std::nullopt;
        const int width = (right - left + 1) * pixelScale;
        if (14 * (width + 1) > 640) return std::nullopt;
        FntGlyph glyph{static_cast<uint8_t>(width), 0, {}};
        for (int y = top; y <= bottom; ++y)
            for (int sy = 0; sy < pixelScale; ++sy)
                for (int x = left; x <= right; ++x)
                    for (int sx = 0; sx < pixelScale; ++sx) {
                        const uint8_t level = mask[y * cell + x];
                        glyph.pixels.push_back(ink[pixelScale == 1 ? level : (level >= 128 ? 255 : 0)]);
                    }
        size_t index = 1;
        while (index < fnt.glyphs.size() &&
               !(tops[index] == top && fnt.glyphs[index].width == width &&
                 fnt.glyphs[index].pixels == glyph.pixels)) ++index;
        if (index == fnt.glyphs.size()) {
            bytes += 2 + 3 + glyph.pixels.size();
            if (bytes > 0x2ee0) return std::nullopt;
            tops.push_back(top);
            fnt.glyphs.push_back(std::move(glyph));
        }
        fnt.charMap[static_cast<unsigned char>(chars[n])] = static_cast<uint8_t>(index);
        highest = std::min(highest, top);
        lowest = std::max(lowest, bottom);
    }
    if (fnt.glyphs.size() == 1) throw std::runtime_error("Font produced no alphanumeric glyphs");
    // The native clear covers 0x5000 bytes, i.e. 32 rows at stride 640.
    if ((lowest - highest + 1) * pixelScale > 32) return std::nullopt;
    for (size_t i = 1; i < tops.size(); ++i)
        fnt.glyphs[i].leadingRows = static_cast<uint8_t>((tops[i] - highest) * pixelScale);
    return fnt;
}

static void fontFromTtf(int argc, char **argv)
{
    constexpr std::string_view alphabet = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789";
    if (argc < 4 || (argc - 4) % 2)
        throw std::runtime_error("Usage: fnt-from-ttf INPUT.ttf OUTPUT.fnt [--palette-vdx SCENE.vdx] [--characters TEXT] [--pixel-scale N]");
    const fs::path font = argv[2], output = argv[3];
    std::string scene, chars(alphabet);
    int pixelScale = 1;
    for (int i = 4; i < argc; i += 2) {
        const std::string_view arg = argv[i];
        if (arg == "--palette-vdx") scene = argv[i+1];
        else if (arg == "--pixel-scale") {
            std::string_view value(argv[i+1]);
            auto [end, error] = std::from_chars(value.data(), value.data() + value.size(), pixelScale);
            if (error != std::errc{} || end != value.data() + value.size() || pixelScale < 1 || pixelScale > 4)
                throw std::runtime_error("--pixel-scale must be an integer from 1 to 4");
        }
        else if (arg == "--characters") {
            chars.clear();
            for (char c : std::string_view(argv[i+1])) {
                if (c == ' ') continue;
                if (alphabet.find(c) == alphabet.npos)
                    throw std::runtime_error("--characters accepts ASCII letters, digits and spaces");
                if (chars.find(c) == chars.npos) chars.push_back(c);
            }
            if (chars.empty()) throw std::runtime_error("No letters or digits selected");
        } else throw std::runtime_error("Unknown font conversion option: " + std::string(arg));
    }
    if (!fs::is_regular_file(font)) throw std::runtime_error("Missing font: " + font.string());
    if (fs::exists(output) && (fs::equivalent(font, output) ||
        (!scene.empty() && fs::exists(scene) && fs::equivalent(scene, output))))
        throw std::runtime_error("Output font must be separate from the input files");
    const auto ink = fontInk(scene);
    std::optional<FntFile> best;
    int bestSize = 0, lo = 1, hi = 64;
    while (lo <= hi) {
        const int size = (lo + hi) / 2;
        auto candidate = rasterizeFont(font, chars, size, ink, pixelScale);
        if (candidate) {
            best = std::move(candidate);
            bestSize = size;
            lo = size + 1;
        } else hi = size - 1;
    }
    if (!best) throw std::runtime_error("Font cannot fit the DOS SPHINX.FNT reader");
    auto bytes = buildGroovieFntBytes(*best);
    writeBinaryFile(output.string(), bytes);
    std::cout << output.string() << ": " << bestSize << " px/em, " << best->glyphs.size()
              << " glyph records, " << bytes.size() << " bytes\n";
}
