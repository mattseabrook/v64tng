#include "vdx_stream.h"
#include "delta.h"
#include "lzss.h"

#include <algorithm>
#include <array>
#include <condition_variable>
#include <chrono>
#include <exception>
#include <mutex>
#include <stdexcept>
#include <thread>

struct VDXStreamDecoder::Impl
{
    struct Frame
    {
        int width = 0, height = 0;
        std::vector<uint8_t> indices;
        std::vector<uint8_t> rgb;
        std::array<RGBColor, 256> palette{};
        bool mergeConsumed = false;
        std::vector<size_t> dirtyRows;
    };
    static constexpr size_t depth = 8;
    VDXFile &destination;
    // The worker never reads the destination or mutable engine state.
    const std::string filename;
    const std::vector<VDXChunk> chunks;
    const std::shared_ptr<const VDXStreamContext> context;
    const uint16_t flags;
    std::array<RGBColor, 256> decodePalette{};
    std::array<uint8_t, 256> preservedEntries{};
    bool mergePending = false;
    std::vector<uint8_t> rowFlags;
    std::vector<uint8_t> decompressed;
    Frame working, delivered;
    std::array<Frame, depth> slots;
    std::mutex mutex;
    std::condition_variable ready, space;
    size_t read = 0, write = 0, count = 0, chunkIndex = 0;
    bool stopping = false, finished = false;
    std::exception_ptr error;
    std::thread worker;

    explicit Impl(VDXFile &source)
        : destination(source), filename(source.filename), chunks(source.chunks),
          context(source.streamContext ? source.streamContext : std::make_shared<const VDXStreamContext>()),
          flags(source.playbackFlags)
    {
        working.palette = decodePalette = context->palette;
        mergePending = context->mergePaletteOnce;
        if (mergePending)
            for (const uint8_t index : context->backgroundIndices) preservedEntries[index] = 1;
        // Audio extraction completes before the worker starts and before the
        // A/V start gate is released. The buffer is then owned by wavPlay.
        source.audioData.clear();
        size_t storedAudioBytes = 0;
        for (const auto &chunk : chunks)
            if (chunk.chunkType == 0x80) storedAudioBytes += chunk.data.size();
        source.audioData.reserve(storedAudioBytes);
        for (const auto &chunk : chunks)
            if (chunk.chunkType == 0x80)
            {
                const auto bytes = decodeChunk(chunk);
                source.audioData.insert(source.audioData.end(), bytes.begin(), bytes.end());
            }
        worker = std::thread([this] { run(); });
    }

    ~Impl()
    {
        {
            std::lock_guard lock(mutex);
            stopping = true;
        }
        space.notify_all();
        ready.notify_all();
        worker.join();
    }

    std::span<const uint8_t> decodeChunk(const VDXChunk &chunk)
    {
        if (!vdxChunkIsCompressed(chunk)) return chunk.data;
        auto size = lzssDecompressInto(chunk.data, chunk.lengthMask, chunk.lengthBits, decompressed);
        if (!size)
            throw std::runtime_error("Invalid compressed VDX chunk in " + filename + ": " + size.error());
        return std::span<const uint8_t>{decompressed}.first(*size);
    }

    bool decode()
    {
        while (chunkIndex < chunks.size())
        {
            const auto &chunk = chunks[chunkIndex++];
            if (chunk.chunkType == 0x00)
            {
                if (!working.indices.empty() || !working.rgb.empty())
                {
                    working.dirtyRows.clear();
                    return true;
                }
                continue;
            }
            if (chunk.chunkType != 0x20 && chunk.chunkType != 0x25) continue;
            const auto bytes = decodeChunk(chunk);
            if (chunk.chunkType == 0x20)
            {
                if (bytes.size() < 6)
                    throw std::runtime_error("Truncated VDX bitmap header in " + filename);
                const auto tilesX = readLittleEndian16(bytes);
                const auto tilesY = readLittleEndian16(bytes.subspan(2));
                if (!tilesX || !tilesY || tilesX > 4096 || tilesY > 4096)
                    throw std::runtime_error("Invalid VDX bitmap dimensions in " + filename);
                const int width = tilesX * 4, height = tilesY * 4;
                if ((working.width && working.width != width) ||
                    (working.height && working.height != height))
                    throw std::runtime_error("VDX frame dimensions changed in " + filename);
                working.width = width;
                working.height = height;
                const size_t pixels = static_cast<size_t>(width) * height;
                working.dirtyRows.resize(static_cast<size_t>(height));
                for (size_t row = 0; row < working.dirtyRows.size(); ++row) working.dirtyRows[row] = row;
                const bool foreground = (flags & (1u << 1)) != 0;
                const bool skipStill = vdxSkipStill(flags) || (flags & (1u << 7)) != 0;
                const auto preserved = mergePending ? std::span<const uint8_t>{preservedEntries}
                    : std::span<const uint8_t>{};
                if (foreground)
                {
                    std::vector<uint8_t> decoded(pixels);
                    if (!getBitmapDataChecked(bytes, decodePalette, {}, decoded))
                        throw std::runtime_error("Invalid VDX foreground still in " + filename);
                    working.indices.assign(pixels, 0);
                    if (context->foregroundIndices.size() == pixels)
                        working.indices = context->foregroundIndices;
                    for (size_t i = 0; i < pixels; ++i)
                        if (decoded[i] != 0xff)
                            working.indices[i] = (flags & (1u << 2)) ? uint8_t{0xff} : decoded[i];
                    working.rgb.clear();
                }
                else if (skipStill)
                {
                    if (!readStillPalette(bytes, decodePalette, preserved))
                        throw std::runtime_error("Invalid VDX bitmap palette in " + filename);
                    if (context->backgroundIndices.size() == pixels)
                    {
                        working.indices = context->backgroundIndices;
                        working.rgb.clear();
                    }
                    else
                    {
                        working.indices.clear();
                        working.rgb.assign(pixels * 3, 0);
                        if (context->background.size() == working.rgb.size())
                            working.rgb = context->background;
                    }
                }
                else
                {
                    working.indices.resize(pixels);
                    if (!getBitmapDataChecked(bytes, decodePalette, {}, working.indices, preserved))
                        throw std::runtime_error("Invalid VDX bitmap payload in " + filename);
                    working.palette = decodePalette;
                    working.rgb.clear();
                }
                if (mergePending)
                {
                    mergePending = false;
                    working.mergeConsumed = true;
                }
            }
            else
            {
                if (working.indices.empty() && working.rgb.empty())
                    throw std::runtime_error("VDX delta frame has no reference frame in " + filename);
                const bool overlay = (flags & (1u << 7)) != 0;
                rowFlags.resize(static_cast<size_t>(working.height));
                if (!getDeltaBitmapDataChecked(bytes, decodePalette,
                    working.indices.empty() ? std::span<uint8_t>{working.rgb} : std::span<uint8_t>{},
                    working.width, working.indices,
                    overlay ? std::span<const uint8_t>{context->foregroundIndices} : std::span<const uint8_t>{}, {}, rowFlags))
                    throw std::runtime_error("Invalid VDX delta payload in " + filename);
                working.dirtyRows.clear();
                for (size_t row = 0; row < rowFlags.size(); ++row)
                    if (rowFlags[row]) working.dirtyRows.push_back(row);
                if (bytes.size() >= 2 && readLittleEndian16(bytes) != 0 && !overlay)
                    working.palette = decodePalette;
            }
            return true;
        }
        return false;
    }

    void run() noexcept
    {
        try
        {
            for (;;)
            {
                {
                    std::unique_lock lock(mutex);
                    space.wait(lock, [&] { return stopping || count < depth; });
                    if (stopping) break;
                }
                if (!decode()) break;
                auto &slot = slots[write];
                slot.width = working.width;
                slot.height = working.height;
                slot.palette = working.palette;
                slot.indices.assign(working.indices.begin(), working.indices.end());
                slot.rgb.assign(working.rgb.begin(), working.rgb.end());
                slot.mergeConsumed = working.mergeConsumed;
                slot.dirtyRows = working.dirtyRows;
                {
                    std::lock_guard lock(mutex);
                    if (stopping) break;
                    write = (write + 1) % depth;
                    ++count;
                }
                ready.notify_one();
            }
        }
        catch (...)
        {
            std::lock_guard lock(mutex);
            error = std::current_exception();
        }
        {
            std::lock_guard lock(mutex);
            finished = true;
        }
        ready.notify_one();
    }

    bool next(const std::function<bool()> &pumpEvents)
    {
        {
            std::unique_lock lock(mutex);
            const auto available = [&] { return stopping || count || finished; };
            while (!available())
            {
                if (!pumpEvents)
                    ready.wait(lock, available);
                else if (!ready.wait_for(lock, std::chrono::milliseconds(8), available))
                {
                    lock.unlock();
                    const bool keepGoing = pumpEvents();
                    lock.lock();
                    if (!keepGoing)
                    {
                        stopping = true;
                        space.notify_all();
                        return false;
                    }
                }
            }
            // Drain successfully decoded frames before publishing a later error.
            if (!count)
            {
                if (error) std::rethrow_exception(error);
                return false;
            }
            std::swap(delivered, slots[read]);
            read = (read + 1) % depth;
            --count;
        }
        space.notify_one();
        destination.width = delivered.width;
        destination.height = delivered.height;
        destination.palette = delivered.palette;
        destination.paletteMergeConsumed = delivered.mergeConsumed;
        destination.streamingUpdates = true;
        const uint64_t version = ++destination.contentVersion;
        const size_t history = version % VDXFile::dirtyHistoryDepth;
        destination.dirtyRowHistory[history] = delivered.dirtyRows;
        destination.dirtyHistoryVersions[history] = version;
        if (destination.frameData.empty())
            destination.frameData.push_back(std::make_shared<std::vector<uint8_t>>());
        auto &rgb = *destination.frameData.front();
        if (!delivered.rgb.empty())
            rgb.swap(delivered.rgb);
        else if (!destination.preferIndexed)
        {
            rgb.resize(delivered.indices.size() * 3);
            materializeIndexedFrame(delivered.indices, delivered.palette, rgb);
        }
        else rgb.clear();
        if (destination.frameIndices.empty())
            destination.frameIndices.push_back(std::make_shared<std::vector<uint8_t>>());
        destination.frameIndices.front()->swap(delivered.indices);
        return true;
    }
};

VDXStreamDecoder::VDXStreamDecoder(VDXFile &source)
{
    bool haveFrame = false;
    for (const auto &chunk : source.chunks)
    {
        if (chunk.chunkType == 0x20 || chunk.chunkType == 0x25)
        {
            haveFrame = true;
            ++totalFrames;
        }
        else if (chunk.chunkType == 0x00 && haveFrame)
            ++totalFrames;
    }
    impl_ = std::make_unique<Impl>(source);
}
VDXStreamDecoder::~VDXStreamDecoder() = default;
bool VDXStreamDecoder::decodeNextFrame(const std::function<bool()> &pumpEvents)
{
    return impl_->next(pumpEvents);
}
