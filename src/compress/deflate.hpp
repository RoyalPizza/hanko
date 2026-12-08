#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

// Deflate compression, RFC 1951, in the zlib wrapper, RFC 1950. One fixed-Huffman block with
// LZ77 matching: simple, and good enough for the streams we write.

// Compresses data into zlib format, replacing the contents of out.
void deflate_zlib(const uint8_t* data, size_t len, std::vector<uint8_t>& out);
