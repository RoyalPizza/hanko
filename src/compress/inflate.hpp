#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

// Deflate decompression, RFC 1951, and the zlib wrapper, RFC 1950.

// Decompresses zlib data (2-byte header, Deflate data, Adler-32). Data without a valid zlib
// header is tried as raw Deflate. Returns false on corrupt or truncated data or a bad
// checksum; out then holds everything decoded before the problem.
bool inflate_zlib(const uint8_t* data, size_t len, std::vector<uint8_t>& out);

// Decompresses raw Deflate data. used is set to the number of input bytes consumed. Same
// failure behaviour as inflate_zlib.
bool inflate_raw(const uint8_t* data, size_t len, std::vector<uint8_t>& out, size_t& used);
