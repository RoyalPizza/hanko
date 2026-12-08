#pragma once

#include <cstdint>
#include <string>
#include <vector>

// An RGBA image, 8 bits per channel, rows top to bottom.
struct Bitmap
{
    int width = 0;
    int height = 0;
    std::vector<uint8_t> pixels; // width * height * 4 bytes: R G B A
};

// Sizes the bitmap and fills it with one opaque color.
void bitmap_create(Bitmap& bitmap, int width, int height, uint8_t r, uint8_t g, uint8_t b);

// Sizes the bitmap and makes it fully transparent (for layers drawn over something else).
void bitmap_create_transparent(Bitmap& bitmap, int width, int height);

// Writes a 24-bit BMP file. path is UTF-8. Logs and returns false on failure.
bool bitmap_write_bmp(const Bitmap& bitmap, const std::string& path);
