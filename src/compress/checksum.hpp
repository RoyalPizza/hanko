#pragma once

#include <cstddef>
#include <cstdint>

// Adler-32 checksum used by the zlib format, RFC 1950 §9. Pass 1 as the starting value.
uint32_t checksum_adler32(uint32_t adler, const uint8_t* data, size_t len);
