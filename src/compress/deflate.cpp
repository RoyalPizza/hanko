#include "compress/deflate.hpp"

#include "compress/checksum.hpp"

#include <array>

constexpr size_t WINDOW_SIZE = 32768;
constexpr size_t MIN_MATCH = 3;
constexpr size_t MAX_MATCH = 258;
constexpr int HASH_BITS = 15;
constexpr size_t HASH_SIZE = (size_t)1 << HASH_BITS;
constexpr int MAX_CHAIN = 64;
constexpr int32_t NO_POSITION = -1;
constexpr int END_OF_BLOCK = 256;
constexpr int LENGTH_CODE_COUNT = 29;
constexpr int DISTANCE_CODE_COUNT = 30;

// RFC 1951 §3.2.5, same tables as the decoder.
constexpr std::array<uint16_t, LENGTH_CODE_COUNT> LENGTH_BASE = {
    3,  4,  5,  6,  7,  8,  9,  10, 11,  13,  15,  17,  19,  23,  27,
    31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258,
};
constexpr std::array<uint8_t, LENGTH_CODE_COUNT> LENGTH_EXTRA = {
    0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0,
};
constexpr std::array<uint16_t, DISTANCE_CODE_COUNT> DISTANCE_BASE = {
    1,   2,   3,   4,   5,   7,    9,    13,   17,   25,   33,   49,   65,    97,    129,
    193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577,
};
constexpr std::array<uint8_t, DISTANCE_CODE_COUNT> DISTANCE_EXTRA = {
    0, 0, 0, 0, 1, 1, 2, 2,  3,  3,  4,  4,  5,  5,  6,
    6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13,
};

// Bits are written least significant first, RFC 1951 §3.1.1.
struct BitWriter
{
    std::vector<uint8_t>* out = nullptr;
    uint32_t bits = 0;
    int bit_count = 0;
};

static void write_bits(BitWriter& writer, uint32_t value, int count);
static void write_code(BitWriter& writer, uint32_t code, int len);
static void write_literal(BitWriter& writer, int symbol);
static void write_match(BitWriter& writer, size_t length, size_t distance);
static void flush_bits(BitWriter& writer);
static uint32_t hash3(const uint8_t* data);

void deflate_zlib(const uint8_t* data, size_t len, std::vector<uint8_t>& out)
{
    out.clear();

    // RFC 1950 §2.2: CMF 0x78 (Deflate, 32K window), FLG 0x01 (check bits, no dictionary).
    out.push_back(0x78);
    out.push_back(0x01);

    BitWriter writer;
    writer.out = &out;

    // One final block with fixed Huffman codes, RFC 1951 §3.2.6.
    write_bits(writer, 1, 1);
    write_bits(writer, 1, 2);

    // Hash chains: head holds the newest position for each 3-byte hash, prev links to the
    // previous position with the same hash.
    std::vector<int32_t> head(HASH_SIZE, NO_POSITION);
    std::vector<int32_t> previous(WINDOW_SIZE, NO_POSITION);

    size_t position = 0;
    while (position < len)
    {
        size_t best_length = 0;
        size_t best_distance = 0;

        if (position + MIN_MATCH <= len)
        {
            uint32_t hash = hash3(data + position);
            int32_t candidate = head[hash];
            size_t max_length = len - position < MAX_MATCH ? len - position : MAX_MATCH;

            for (int chain = 0; chain < MAX_CHAIN && candidate != NO_POSITION; chain++)
            {
                size_t distance = position - (size_t)candidate;
                if (distance > WINDOW_SIZE)
                {
                    break;
                }

                size_t length = 0;
                while (length < max_length &&
                       data[(size_t)candidate + length] == data[position + length])
                {
                    length++;
                }

                if (length > best_length)
                {
                    best_length = length;
                    best_distance = distance;
                    if (length == max_length)
                    {
                        break;
                    }
                }

                candidate = previous[(size_t)candidate % WINDOW_SIZE];
            }
        }

        size_t advance = 1;
        if (best_length >= MIN_MATCH)
        {
            write_match(writer, best_length, best_distance);
            advance = best_length;
        }
        else
        {
            write_literal(writer, data[position]);
        }

        // Insert every position we pass into the hash chains.
        for (size_t i = 0; i < advance; i++)
        {
            size_t at = position + i;
            if (at + MIN_MATCH <= len)
            {
                uint32_t hash = hash3(data + at);
                previous[at % WINDOW_SIZE] = head[hash];
                head[hash] = (int32_t)at;
            }
        }
        position += advance;
    }

    write_literal(writer, END_OF_BLOCK);
    flush_bits(writer);

    uint32_t adler = checksum_adler32(1, data, len);
    out.push_back((uint8_t)(adler >> 24));
    out.push_back((uint8_t)(adler >> 16));
    out.push_back((uint8_t)(adler >> 8));
    out.push_back((uint8_t)adler);
}

static void write_bits(BitWriter& writer, uint32_t value, int count)
{
    writer.bits |= value << writer.bit_count;
    writer.bit_count += count;
    while (writer.bit_count >= 8)
    {
        writer.out->push_back((uint8_t)writer.bits);
        writer.bits >>= 8;
        writer.bit_count -= 8;
    }
}

// Huffman codes are packed most significant bit first, so reverse before writing.
static void write_code(BitWriter& writer, uint32_t code, int len)
{
    uint32_t reversed = 0;
    for (int i = 0; i < len; i++)
    {
        reversed = (reversed << 1) | ((code >> i) & 1);
    }
    write_bits(writer, reversed, len);
}

// RFC 1951 §3.2.6: fixed literal/length codes.
static void write_literal(BitWriter& writer, int symbol)
{
    if (symbol < 144)
    {
        write_code(writer, (uint32_t)(0x30 + symbol), 8);
    }
    else if (symbol < 256)
    {
        write_code(writer, (uint32_t)(0x190 + symbol - 144), 9);
    }
    else if (symbol < 280)
    {
        write_code(writer, (uint32_t)(symbol - 256), 7);
    }
    else
    {
        write_code(writer, (uint32_t)(0xC0 + symbol - 280), 8);
    }
}

static void write_match(BitWriter& writer, size_t length, size_t distance)
{
    int length_index = LENGTH_CODE_COUNT - 1;
    while (LENGTH_BASE[length_index] > length)
    {
        length_index--;
    }
    write_literal(writer, 257 + length_index);
    write_bits(writer, (uint32_t)(length - LENGTH_BASE[length_index]), LENGTH_EXTRA[length_index]);

    int distance_index = DISTANCE_CODE_COUNT - 1;
    while (DISTANCE_BASE[distance_index] > distance)
    {
        distance_index--;
    }
    write_code(writer, (uint32_t)distance_index, 5);
    write_bits(writer, (uint32_t)(distance - DISTANCE_BASE[distance_index]),
               DISTANCE_EXTRA[distance_index]);
}

static void flush_bits(BitWriter& writer)
{
    if (writer.bit_count > 0)
    {
        writer.out->push_back((uint8_t)writer.bits);
    }
    writer.bits = 0;
    writer.bit_count = 0;
}

static uint32_t hash3(const uint8_t* data)
{
    uint32_t value = ((uint32_t)data[0] << 16) | ((uint32_t)data[1] << 8) | data[2];
    return (value * 2654435761u) >> (32 - HASH_BITS);
}
