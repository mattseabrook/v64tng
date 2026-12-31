#include "cursor_decode.h"
#include "extract.h"
#include <algorithm>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <print>
#include <stdexcept>

/*
===============================================================================
Function Name: decompressCursorBlob

Description:
    - Decompresses a cursor blob from the ROB.GJD file.
    - The function reads the compressed data and decompresses it using a custom
      algorithm. The decompressed data is stored in a vector of uint8_t.

Parameters:
    - compressed: A span of uint8_t representing the compressed data.
===============================================================================
*/
std::vector<uint8_t> decompressCursorBlob(std::span<const uint8_t> compressed)
{
    std::vector<uint8_t> output;
    // Cursor blobs decompress to ~4-8KB typically, start smaller than 64KB
    output.reserve(8192);

    size_t inPos = 0;
    bool finished = false;
    while (!finished && inPos < compressed.size())
    {
        if (inPos >= compressed.size())
            break; // Just in case
        uint8_t flagByte = compressed[inPos++];
        for (int i = 0; i < 8 && !finished && inPos <= compressed.size(); ++i)
        {
            if (flagByte & 1)
            {
                if (inPos < compressed.size())
                    output.push_back(compressed[inPos++]);
                else
                    finished = true; // End mid-literal
            }
            else
            {
                if (inPos + 1 < compressed.size())
                {
                    uint8_t var_8 = compressed[inPos++];
                    uint8_t offsetLen = compressed[inPos++];
                    if (var_8 == 0 && offsetLen == 0)
                    {
                        finished = true;
                    }
                    else
                    {
                        uint8_t length = (offsetLen & 0x0F) + 3;
                        uint16_t offset = (static_cast<uint16_t>(offsetLen >> 4) << 8) + var_8;
                        if (!offset || output.size() < offset)
                            throw std::runtime_error("Invalid offset: " + std::to_string(offset));
                        const size_t start = output.size();
                        output.resize(start + length);
                        auto *destination = output.data() + start;
                        if (offset >= length)
                            std::memcpy(destination, destination - offset, length);
                        else if (offset == 1)
                            std::memset(destination, destination[-1], length);
                        else
                            for (size_t copied = 0; copied < length;)
                            {
                                const size_t count = (std::min)(size_t(offset), size_t(length) - copied);
                                std::memcpy(destination + copied, destination + copied - offset, count);
                                copied += count;
                            }
                    }
                }
                else
                {
                    finished = true; // End mid-reference
                }
            }
            flagByte >>= 1;
        }
    }
    return output;
}

/*
===============================================================================
Function Name: getCursorBlob

Description:
    - Retrieves a specific cursor blob from the ROB.GJD file.
    - The function takes a span of uint8_t representing the compressed data and
      an index to identify which cursor blob to retrieve.

Parameters:
    - robBuffer: A span of uint8_t representing the compressed data.
    - blobIndex: The index of the cursor blob to retrieve.
===============================================================================
*/
std::span<const uint8_t> getCursorBlob(std::span<const uint8_t> robBuffer, size_t blobIndex)
{
    if (blobIndex >= CursorBlobs.size() || CursorBlobs[blobIndex].offset >= robBuffer.size())
        throw std::runtime_error("Cursor blob is outside ROB.GJD");
    return robBuffer.subspan(CursorBlobs[blobIndex].offset);
}

/*
===============================================================================
Function Name: unpackCursorBlob

Description:
    - Unpacks a cursor blob from the ROB.GJD file.
    - The function decompresses the blob and extracts the pixel data for each
      frame. The pixel data is then saved as RGB .RAW files in the specified
      directory.

Parameters:
    - compressed: A span of uint8_t representing the compressed data.
    - rawDir: The directory where the RGB .RAW files will be saved.
    - palette: A span of uint8_t representing the color palette.
===============================================================================
*/
CursorImage unpackCursorBlob(std::span<const uint8_t> blobData)
{
    auto decomp = decompressCursorBlob(blobData);

    if (decomp.size() < 5)
        throw std::runtime_error("Decompressed data too small for header");

    uint8_t width = decomp[0];
    uint8_t height = decomp[1];
    uint8_t frames = decomp[2];
    if (!width || !height || !frames)
        throw std::runtime_error("Cursor dimensions and frame count must be nonzero");
    size_t pixelOffset = 5;
    size_t pixelSize = static_cast<size_t>(width) * height * frames;

    if (decomp.size() < pixelOffset + pixelSize)
        throw std::runtime_error("Decompressed data too small for pixels");

    CursorImage img{width, height, frames, {}};
    img.pixels.assign(decomp.begin() + pixelOffset, decomp.begin() + pixelOffset + pixelSize);
    return img;
}

/*
===============================================================================
Function Name: cursorFrameToRGBA

Description:
    - Converts a specific frame of a cursor image to RGBA format.
    - The function takes a CursorImage object, the frame index, and a palette
      to convert the pixel data to RGBA format. The resulting RGBA data is
      returned as a vector of uint8_t.

Parameters:
    - img: A CursorImage object representing the cursor image.
    - frameIdx: The index of the frame to convert.
    - palette: A span of uint8_t representing the color palette.
===============================================================================
*/
std::vector<uint8_t> cursorFrameToRGBA(const CursorImage &img, size_t frameIdx, std::span<const uint8_t> palette)
{
    if (frameIdx >= img.frames)
    {
        throw std::runtime_error("Frame index out of bounds");
    }

    size_t frameSize = img.width * img.height;
    size_t frameStart = frameIdx * frameSize;
    if (!frameSize || frameStart > img.pixels.size() || frameSize > img.pixels.size() - frameStart)
        throw std::runtime_error("Cursor frame pixels are truncated");
    std::vector<uint8_t> rgba;
    rgba.reserve(frameSize * 4); // RGBA = 4 bytes per pixel

    for (size_t p = 0; p < frameSize; ++p)
    {
        uint8_t idx = img.pixels[frameStart + p] & 31; // Mask to 5-bit index (0-31)
        if (idx * 3 + 2 >= palette.size())
        {
            throw std::runtime_error("Palette index out of bounds: " + std::to_string(idx));
        }
        // RGB from palette
        rgba.push_back(palette[idx * 3 + 0]); // R
        rgba.push_back(palette[idx * 3 + 1]); // G
        rgba.push_back(palette[idx * 3 + 2]); // B
        // Alpha: 0xFF (opaque) unless index is 0 (transparent)
        rgba.push_back(idx == 0 ? 0x00 : 0xFF);
    }
    return rgba;
}

/*
===============================================================================
Function Name: extractCursors

Description:
	- Creates   <ROB>_GJD/
		├─ 0x00000/PNG/00.png …
		├─ 0x0182F/PNG/00.png …
		└─ …                                             (one sub‑dir per blob)

Parameters:
	- robFilename : path to ROB.GJD
===============================================================================
*/
void extractCursors(const std::string_view &robFilename)
{
	// Open the ROB.GJD file
	std::ifstream file{robFilename.data(), std::ios::binary | std::ios::ate};
	if (!file)
	{
		throw std::runtime_error("Cannot open cursor archive: " + std::string(robFilename));
	}

	// Load entire file into memory
	std::vector<uint8_t> buffer(static_cast<size_t>(file.tellg()));
	file.seekg(0).read(reinterpret_cast<char *>(buffer.data()), buffer.size());

	// Verify file size for palettes
	if (buffer.size() < ::CursorPaletteSizeBytes * ::NumCursorPalettes)
	{
		throw std::runtime_error("ROB.GJD is too small to contain the cursor palettes");
	}

	// Calculate palette block offset
	const size_t paletteBlockOffset = buffer.size() - ::CursorPaletteSizeBytes * ::NumCursorPalettes;

	// Create root directory (e.g., ROB_GJD)
	std::filesystem::path rootDir = std::filesystem::path(robFilename).stem().string() + "_GJD";
	std::filesystem::create_directories(rootDir);

	bool failed = false;
	// Process each cursor blob
	for (size_t i = 0; i < ::CursorBlobs.size(); ++i)
	{
		const auto &meta = ::CursorBlobs[i];
		std::println("\n[Processing Cursor {}] Offset: 0x{:X}", i, meta.offset);

		// Create subdirectory (e.g., 0x00000/PNG)
		std::string hexDir = std::format("0x{:05X}", meta.offset);
		std::filesystem::path pngDir = rootDir / hexDir / "PNG";
		std::filesystem::create_directories(pngDir);

		try
		{
			// Extract and unpack the blob
			auto blob = getCursorBlob(buffer, i);
			CursorImage img = unpackCursorBlob(blob);

			// Validate dimensions
			if (img.width == 0 || img.height == 0)
				throw std::runtime_error("Invalid cursor dimensions");

			// Load palette
			const size_t palOff = paletteBlockOffset + meta.paletteIdx * ::CursorPaletteSizeBytes;
			if (palOff + ::CursorPaletteSizeBytes > buffer.size())
				throw std::runtime_error("Palette offset out of bounds");
			std::span<const uint8_t> pal(&buffer[palOff], ::CursorPaletteSizeBytes);

			// Determine digits for filename padding based on frame count
			const size_t digits = (img.frames >= 100) ? 3 : 2;

			// Write PNGs for each frame using the header's frame count (img.frames)
			for (size_t f = 0; f < img.frames; ++f)
			{
				auto rgba = cursorFrameToRGBA(img, f, pal);
				std::string fn = std::format("{:0>{}}.png", f, digits);
				std::filesystem::path outPath = pngDir / fn;
				savePNG(outPath.string(), rgba, img.width, img.height, true);
				std::println("  Wrote: {}", outPath.filename().string());
			}
		}
		catch (const std::exception &e)
		{
			std::println(stderr, "FAILED: {}", e.what());
			failed = true;
		}
	}
	if (failed) throw std::runtime_error("One or more cursor extractions failed");
}
