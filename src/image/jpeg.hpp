#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

// JPEG decoding, ITU T.81: baseline, extended sequential and progressive DCT with Huffman
// coding (SOF0, SOF1, SOF2), 8-bit samples, 1, 3 or 4 components, any sampling factors,
// restart intervals. Used for PDF's DCTDecode filter (ISO 32000-1 §7.4.8).

struct JpegImage
{
    int width = 0;
    int height = 0;
    int components = 0;
    // width * height * components bytes, row by row. Three components are converted from
    // YCbCr to RGB, four from YCCK to CMYK when the Adobe marker says they were transformed
    // (otherwise they are left as stored).
    std::vector<uint8_t> samples;
};

// Decodes a JPEG file. Logs and returns false for unsupported kinds (arithmetic coding,
// lossless, 12-bit) and broken data.
bool jpeg_decode(const uint8_t* data, size_t len, JpegImage& image);
