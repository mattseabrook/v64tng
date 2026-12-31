// extract.h

#ifndef EXTRACT_H
#define EXTRACT_H

#include <string>
#include <vector>
#include <string_view>
#include <span>
#include "bitmap.h"

#include <png.h>

void extractCursors(const std::string_view &robFilename);
void savePNG(const std::string &filename, const std::vector<uint8_t> &imageData, int width, int height, bool hasAlpha = false);
void savePNG(const std::string &filename, const std::vector<uint8_t> &imageData, int width, int height, bool hasAlpha, std::span<const RGBColor> palette);
std::vector<uint8_t> loadPNG(const std::string& filename, int& width, int& height);

#endif
