#include "compress/checksum.hpp"

constexpr uint32_t ADLER_MOD = 65521;
// Largest block that can be summed before the 32-bit sums could overflow.
constexpr size_t ADLER_BLOCK = 5552;

uint32_t checksum_adler32(uint32_t adler, const uint8_t* data, size_t len)
{
    uint32_t a = adler & 0xFFFF;
    uint32_t b = adler >> 16;

    while (len > 0)
    {
        size_t block = len < ADLER_BLOCK ? len : ADLER_BLOCK;
        len -= block;
        for (size_t i = 0; i < block; i++)
        {
            a += data[i];
            b += a;
        }
        data += block;
        a %= ADLER_MOD;
        b %= ADLER_MOD;
    }

    return (b << 16) | a;
}
