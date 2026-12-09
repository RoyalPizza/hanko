#include "compress/inflate.hpp"

#include "compress/checksum.hpp"

#include <array>

constexpr int MAX_CODE_BITS = 15;
constexpr int LITERAL_CODES = 288;
constexpr int DISTANCE_CODES = 30;
constexpr int CODE_LENGTH_CODES = 19;
constexpr int END_OF_BLOCK = 256;
constexpr int FIRST_LENGTH_CODE = 257;
constexpr int LENGTH_CODE_COUNT = 29;
// Deflate expands up to 1032:1, and filters can be chained, so a few KB can claim gigabytes.
// No stream we use (content, fonts, object and xref streams) comes near this.
constexpr size_t MAX_OUTPUT = (size_t)256 * 1024 * 1024;

// RFC 1951 §3.2.5: base lengths and extra bits for length codes 257..285.
constexpr std::array<uint16_t, LENGTH_CODE_COUNT> LENGTH_BASE = {
    3,  4,  5,  6,  7,  8,  9,  10, 11,  13,  15,  17,  19,  23,  27,
    31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258,
};
constexpr std::array<uint8_t, LENGTH_CODE_COUNT> LENGTH_EXTRA = {
    0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0,
};

// RFC 1951 §3.2.5: base distances and extra bits for distance codes 0..29.
constexpr std::array<uint16_t, DISTANCE_CODES> DISTANCE_BASE = {
    1,   2,   3,   4,   5,   7,    9,    13,   17,   25,   33,   49,   65,    97,    129,
    193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577,
};
constexpr std::array<uint8_t, DISTANCE_CODES> DISTANCE_EXTRA = {
    0, 0, 0, 0, 1, 1, 2, 2,  3,  3,  4,  4,  5,  5,  6,
    6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13,
};

// RFC 1951 §3.2.7: order in which code length code lengths are stored.
constexpr std::array<uint8_t, CODE_LENGTH_CODES> CODE_LENGTH_ORDER = {
    16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15,
};

// Bits are read least significant first, RFC 1951 §3.1.1.
struct InflateBitReader
{
    const uint8_t* data = nullptr;
    size_t len = 0;
    size_t position = 0;
    uint32_t bits = 0;
    int bit_count = 0;
    bool overrun = false;
};

// Canonical Huffman code: how many codes have each length, and the symbols sorted by code.
struct Huffman
{
    std::array<uint16_t, MAX_CODE_BITS + 1> counts = {};
    std::array<uint16_t, LITERAL_CODES> symbols = {};
};

static uint32_t read_bits(InflateBitReader& reader, int count);
static bool huffman_build(Huffman& huffman, const uint8_t* lengths, int count);
static bool huffman_decode(InflateBitReader& reader, const Huffman& huffman, int& symbol);
static bool inflate_stored(InflateBitReader& reader, std::vector<uint8_t>& out);
static bool inflate_fixed(InflateBitReader& reader, std::vector<uint8_t>& out);
static bool inflate_dynamic(InflateBitReader& reader, std::vector<uint8_t>& out);
static bool inflate_codes(InflateBitReader& reader, const Huffman& literals,
                          const Huffman& distances, std::vector<uint8_t>& out);

bool inflate_zlib(const uint8_t* data, size_t len, std::vector<uint8_t>& out)
{
    out.clear();

    // RFC 1950 §2.2: CMF (method 8, window <= 32K) and FLG, together a multiple of 31, no
    // preset dictionary.
    bool has_header = len >= 2 && (data[0] & 0x0F) == 8 && (data[0] >> 4) <= 7 &&
                      ((data[0] << 8) | data[1]) % 31 == 0 && (data[1] & 0x20) == 0;
    if (!has_header)
    {
        size_t used = 0;
        return inflate_raw(data, len, out, used);
    }

    size_t used = 0;
    if (!inflate_raw(data + 2, len - 2, out, used))
    {
        return false;
    }

    size_t check_position = 2 + used;
    if (check_position + 4 > len)
    {
        // Missing checksum is common in PDFs; the data itself decoded fine.
        return true;
    }

    uint32_t expected =
        ((uint32_t)data[check_position] << 24) | ((uint32_t)data[check_position + 1] << 16) |
        ((uint32_t)data[check_position + 2] << 8) | (uint32_t)data[check_position + 3];
    return checksum_adler32(1, out.data(), out.size()) == expected;
}

bool inflate_raw(const uint8_t* data, size_t len, std::vector<uint8_t>& out, size_t& used)
{
    InflateBitReader reader;
    reader.data = data;
    reader.len = len;

    bool final_block = false;
    bool ok = true;
    while (!final_block && ok)
    {
        final_block = read_bits(reader, 1) == 1;
        uint32_t block_type = read_bits(reader, 2);
        if (reader.overrun)
        {
            ok = false;
            break;
        }

        switch (block_type)
        {
            case 0:
                ok = inflate_stored(reader, out);
                break;
            case 1:
                ok = inflate_fixed(reader, out);
                break;
            case 2:
                ok = inflate_dynamic(reader, out);
                break;
            default:
                ok = false;
                break;
        }
    }

    // Whole bytes still in the bit buffer weren't consumed.
    used = reader.position - (size_t)(reader.bit_count / 8);
    return ok && !reader.overrun;
}

static uint32_t read_bits(InflateBitReader& reader, int count)
{
    while (reader.bit_count < count)
    {
        if (reader.position >= reader.len)
        {
            reader.overrun = true;
            return 0;
        }
        reader.bits |= (uint32_t)reader.data[reader.position++] << reader.bit_count;
        reader.bit_count += 8;
    }

    uint32_t value = reader.bits & ((1u << count) - 1);
    reader.bits >>= count;
    reader.bit_count -= count;
    return value;
}

// RFC 1951 §3.2.2: codes of the same length are consecutive, shorter codes come first, and
// within a length symbols are in order. Returns false if the lengths oversubscribe the code
// space. Incomplete codes are allowed (a lone distance code is legal).
static bool huffman_build(Huffman& huffman, const uint8_t* lengths, int count)
{
    huffman.counts.fill(0);
    for (int symbol = 0; symbol < count; symbol++)
    {
        huffman.counts[lengths[symbol]]++;
    }
    huffman.counts[0] = 0;

    int remaining = 1;
    for (int len = 1; len <= MAX_CODE_BITS; len++)
    {
        remaining = remaining * 2 - huffman.counts[len];
        if (remaining < 0)
        {
            return false;
        }
    }

    std::array<uint16_t, MAX_CODE_BITS + 1> offsets = {};
    for (int len = 1; len < MAX_CODE_BITS; len++)
    {
        offsets[len + 1] = (uint16_t)(offsets[len] + huffman.counts[len]);
    }

    for (int symbol = 0; symbol < count; symbol++)
    {
        if (lengths[symbol] != 0)
        {
            huffman.symbols[offsets[lengths[symbol]]++] = (uint16_t)symbol;
        }
    }

    return true;
}

// Reads one bit at a time, growing the code, until it falls inside the range of codes of the
// current length.
static bool huffman_decode(InflateBitReader& reader, const Huffman& huffman, int& symbol)
{
    int code = 0;
    int first = 0;
    int index = 0;
    for (int len = 1; len <= MAX_CODE_BITS; len++)
    {
        code |= (int)read_bits(reader, 1);
        if (reader.overrun)
        {
            return false;
        }

        int count = huffman.counts[len];
        if (code - first < count)
        {
            symbol = huffman.symbols[index + code - first];
            return true;
        }

        index += count;
        first = (first + count) << 1;
        code <<= 1;
    }

    return false;
}

// RFC 1951 §3.2.4: byte-aligned LEN, NLEN, then LEN raw bytes.
static bool inflate_stored(InflateBitReader& reader, std::vector<uint8_t>& out)
{
    reader.bits = 0;
    reader.bit_count = 0;

    if (reader.position + 4 > reader.len)
    {
        reader.overrun = true;
        return false;
    }

    const uint8_t* header = reader.data + reader.position;
    uint32_t len = (uint32_t)header[0] | ((uint32_t)header[1] << 8);
    uint32_t nlen = (uint32_t)header[2] | ((uint32_t)header[3] << 8);
    reader.position += 4;
    if ((len ^ 0xFFFF) != nlen)
    {
        return false;
    }

    if (out.size() + len > MAX_OUTPUT)
    {
        return false;
    }

    size_t available = reader.len - reader.position;
    size_t copy = len <= available ? len : available;
    out.insert(out.end(), reader.data + reader.position, reader.data + reader.position + copy);
    reader.position += copy;
    if (copy < len)
    {
        reader.overrun = true;
        return false;
    }

    return true;
}

// RFC 1951 §3.2.6: fixed code lengths.
static bool inflate_fixed(InflateBitReader& reader, std::vector<uint8_t>& out)
{
    std::array<uint8_t, LITERAL_CODES> literal_lengths = {};
    for (int symbol = 0; symbol < LITERAL_CODES; symbol++)
    {
        if (symbol < 144)
        {
            literal_lengths[symbol] = 8;
        }
        else if (symbol < 256)
        {
            literal_lengths[symbol] = 9;
        }
        else if (symbol < 280)
        {
            literal_lengths[symbol] = 7;
        }
        else
        {
            literal_lengths[symbol] = 8;
        }
    }

    std::array<uint8_t, DISTANCE_CODES> distance_lengths = {};
    distance_lengths.fill(5);

    Huffman literals;
    Huffman distances;
    huffman_build(literals, literal_lengths.data(), LITERAL_CODES);
    huffman_build(distances, distance_lengths.data(), DISTANCE_CODES);
    return inflate_codes(reader, literals, distances, out);
}

// RFC 1951 §3.2.7: code lengths are themselves Huffman coded.
static bool inflate_dynamic(InflateBitReader& reader, std::vector<uint8_t>& out)
{
    int literal_count = (int)read_bits(reader, 5) + 257;
    int distance_count = (int)read_bits(reader, 5) + 1;
    int code_length_count = (int)read_bits(reader, 4) + 4;
    if (reader.overrun || literal_count > 286 || distance_count > DISTANCE_CODES)
    {
        return false;
    }

    std::array<uint8_t, CODE_LENGTH_CODES> code_length_lengths = {};
    for (int i = 0; i < code_length_count; i++)
    {
        code_length_lengths[CODE_LENGTH_ORDER[i]] = (uint8_t)read_bits(reader, 3);
    }

    Huffman code_lengths;
    if (reader.overrun ||
        !huffman_build(code_lengths, code_length_lengths.data(), CODE_LENGTH_CODES))
    {
        return false;
    }

    // Literal/length and distance code lengths form one sequence; repeats may cross over.
    std::array<uint8_t, LITERAL_CODES + DISTANCE_CODES> lengths = {};
    int total = literal_count + distance_count;
    int index = 0;
    while (index < total)
    {
        int symbol = 0;
        if (!huffman_decode(reader, code_lengths, symbol))
        {
            return false;
        }

        if (symbol < 16)
        {
            lengths[index++] = (uint8_t)symbol;
            continue;
        }

        uint8_t value = 0;
        int repeat = 0;
        if (symbol == 16)
        {
            if (index == 0)
            {
                return false;
            }
            value = lengths[index - 1];
            repeat = 3 + (int)read_bits(reader, 2);
        }
        else if (symbol == 17)
        {
            repeat = 3 + (int)read_bits(reader, 3);
        }
        else
        {
            repeat = 11 + (int)read_bits(reader, 7);
        }

        if (reader.overrun || index + repeat > total)
        {
            return false;
        }

        for (int i = 0; i < repeat; i++)
        {
            lengths[index++] = value;
        }
    }

    if (lengths[END_OF_BLOCK] == 0)
    {
        return false;
    }

    Huffman literals;
    Huffman distances;
    if (!huffman_build(literals, lengths.data(), literal_count) ||
        !huffman_build(distances, lengths.data() + literal_count, distance_count))
    {
        return false;
    }

    return inflate_codes(reader, literals, distances, out);
}

// RFC 1951 §3.2.5: literals, end of block, and length/distance pairs copying earlier output.
static bool inflate_codes(InflateBitReader& reader, const Huffman& literals,
                          const Huffman& distances, std::vector<uint8_t>& out)
{
    while (true)
    {
        int symbol = 0;
        if (!huffman_decode(reader, literals, symbol))
        {
            return false;
        }

        if (out.size() >= MAX_OUTPUT)
        {
            return false;
        }

        if (symbol < END_OF_BLOCK)
        {
            out.push_back((uint8_t)symbol);
            continue;
        }

        if (symbol == END_OF_BLOCK)
        {
            return true;
        }

        int length_index = symbol - FIRST_LENGTH_CODE;
        if (length_index >= LENGTH_CODE_COUNT)
        {
            return false;
        }
        size_t length = LENGTH_BASE[length_index] + read_bits(reader, LENGTH_EXTRA[length_index]);

        int distance_symbol = 0;
        if (!huffman_decode(reader, distances, distance_symbol) ||
            distance_symbol >= DISTANCE_CODES)
        {
            return false;
        }
        size_t distance =
            DISTANCE_BASE[distance_symbol] + read_bits(reader, DISTANCE_EXTRA[distance_symbol]);

        if (reader.overrun || distance > out.size())
        {
            return false;
        }

        // Byte by byte: the source may overlap the bytes being written (runs).
        size_t from = out.size() - distance;
        for (size_t i = 0; i < length; i++)
        {
            uint8_t byte = out[from + i];
            out.push_back(byte);
        }
    }
}
