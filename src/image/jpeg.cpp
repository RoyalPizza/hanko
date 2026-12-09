#include "image/jpeg.hpp"

#include "log.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>

constexpr int MAX_COMPONENTS = 4;
constexpr int BLOCK = 8;
constexpr int BLOCK_SIZE = 64;
constexpr int HUFFMAN_FAST_BITS = 9;
constexpr int64_t MAX_PIXELS = 64LL * 1024 * 1024;
constexpr double PI = 3.14159265358979323846;

// Markers, ITU T.81 Table B.1.
constexpr uint8_t MARKER_SOF0 = 0xC0; // baseline DCT
constexpr uint8_t MARKER_SOF1 = 0xC1; // extended sequential DCT
constexpr uint8_t MARKER_SOF2 = 0xC2; // progressive DCT
constexpr uint8_t MARKER_DHT = 0xC4;
constexpr uint8_t MARKER_RST0 = 0xD0;
constexpr uint8_t MARKER_RST7 = 0xD7;
constexpr uint8_t MARKER_SOI = 0xD8;
constexpr uint8_t MARKER_EOI = 0xD9;
constexpr uint8_t MARKER_SOS = 0xDA;
constexpr uint8_t MARKER_DQT = 0xDB;
constexpr uint8_t MARKER_DRI = 0xDD;
constexpr uint8_t MARKER_APP14 = 0xEE;

// T.81 Figure A.6: the zig-zag order of coefficients in a block.
constexpr uint8_t ZIGZAG[BLOCK_SIZE] = {
    0,  1,  8,  16, 9,  2,  3,  10, 17, 24, 32, 25, 18, 11, 4,  5,  12, 19, 26, 33, 40, 48,
    41, 34, 27, 20, 13, 6,  7,  14, 21, 28, 35, 42, 49, 56, 57, 50, 43, 36, 29, 22, 15, 23,
    30, 37, 44, 51, 58, 59, 52, 45, 38, 31, 39, 46, 53, 60, 61, 54, 47, 55, 62, 63,
};

// T.81 Annex C and F.2.2.3: a Huffman table as code counts per length and the values, with
// the smallest and largest code of each length for decoding.
struct HuffmanTable
{
    bool defined = false;
    std::array<uint8_t, 256> values = {};
    std::array<int32_t, 17> min_code = {};
    std::array<int32_t, 18> max_code = {}; // -1 when no codes have that length
    std::array<int32_t, 17> first_index = {};
    // Codes of HUFFMAN_FAST_BITS or fewer: indexed by the next bits, length << 8 | value (0 if
    // the code is longer).
    std::array<uint16_t, 1 << 9> fast = {};
};

struct Component
{
    int id = 0;
    int horizontal = 1; // sampling factors
    int vertical = 1;
    int quantization = 0;
    int dc_table = 0;
    int ac_table = 0;
    int dc_prediction = 0;
    int plane_width = 0; // in samples, padded to whole MCUs
    int plane_height = 0;
    std::vector<uint8_t> plane;
    // Quantized coefficients of every block (natural order), gathered over all scans and
    // transformed at the end: progressive files send them in several passes.
    int blocks_across = 0;
    int blocks_down = 0;
    std::vector<int16_t> coefficients;
};

// What one scan carries (T.81 G.1.1): the band of coefficients Ss..Se, and Ah/Al, the bit
// position refined from and to.
struct ScanBand
{
    int start = 0;
    int end = 63;
    int high = 0;
    int low = 0;
};

// Named for this file: two structs with one name in different files are one type to the
// linker, and it kept the other file's constructor (an overflow ASan found).
struct JpegBitReader
{
    const uint8_t* data = nullptr;
    size_t len = 0;
    size_t position = 0;
    uint32_t buffer = 0; // the next bits, from the top
    int count = 0;       // how many of buffer's bits are data
};

struct Decoder
{
    std::array<std::array<uint16_t, BLOCK_SIZE>, 4> quantization = {};
    std::array<HuffmanTable, 4> dc_tables;
    std::array<HuffmanTable, 4> ac_tables;
    std::array<Component, MAX_COMPONENTS> components;
    int component_count = 0;
    int width = 0;
    int height = 0;
    int max_horizontal = 1;
    int max_vertical = 1;
    int mcus_across = 0;
    int mcus_down = 0;
    int restart_interval = 0;
    bool frame_seen = false;
    bool progressive = false;
    int eob_run = 0; // progressive AC scans: blocks left in a run of empty blocks
    bool adobe = false;
    int adobe_transform = -1;
    double cosines[BLOCK][BLOCK] = {}; // cosines[x][u] = C(u)/2 * cos((2x+1)u*pi/16)
};

static uint16_t read_u16(const uint8_t* data);
static bool read_quantization(Decoder& decoder, const uint8_t* data, size_t len);
static bool read_huffman(Decoder& decoder, const uint8_t* data, size_t len);
static bool read_frame(Decoder& decoder, const uint8_t* data, size_t len);
static bool read_scan(Decoder& decoder, const uint8_t* header, size_t header_len,
                      const uint8_t* file, size_t file_len, size_t& position);
static void fill_bits(JpegBitReader& reader);
static int peek_bits(JpegBitReader& reader, int count);
static void skip_bits(JpegBitReader& reader, int count);
static int read_bit(JpegBitReader& reader);
static int read_bits(JpegBitReader& reader, int count);
static int decode_huffman(JpegBitReader& reader, const HuffmanTable& table);
static int extend(int value, int size);
static bool decode_block(Decoder& decoder, JpegBitReader& reader, Component& component,
                         int block_x, int block_y, const ScanBand& band);
static bool decode_sequential(Decoder& decoder, JpegBitReader& reader, Component& component,
                              int16_t* block);
static bool decode_dc_first(JpegBitReader& reader, const Decoder& decoder, Component& component,
                            int16_t* block, int low);
static bool decode_ac_first(Decoder& decoder, JpegBitReader& reader, const Component& component,
                            int16_t* block, const ScanBand& band);
static bool decode_ac_refine(Decoder& decoder, JpegBitReader& reader, const Component& component,
                             int16_t* block, const ScanBand& band);
static void reconstruct(Decoder& decoder);
static void inverse_dct(const Decoder& decoder, const int* coefficients, uint8_t* out, int stride);
static void restart(JpegBitReader& reader, Decoder& decoder);
static void output(const Decoder& decoder, JpegImage& image);
static uint8_t sample_component(const Decoder& decoder, const Component& component, int x, int y);
static uint8_t clamp_byte(double value);

bool jpeg_decode(const uint8_t* data, size_t len, JpegImage& image)
{
    image = JpegImage{};
    if (len < 4 || data[0] != 0xFF || data[1] != MARKER_SOI)
    {
        log_error("JPEG: no start-of-image marker");
        return false;
    }

    Decoder decoder;
    for (int x = 0; x < BLOCK; x++)
    {
        for (int u = 0; u < BLOCK; u++)
        {
            double scale = u == 0 ? 1.0 / std::sqrt(2.0) : 1.0;
            decoder.cosines[x][u] = scale / 2.0 * std::cos((2 * x + 1) * u * PI / 16.0);
        }
    }

    size_t position = 2;
    bool scanned = false;
    while (position + 4 <= len)
    {
        // Markers may be padded with any number of 0xFF bytes (T.81 B.1.1.2).
        if (data[position] != 0xFF)
        {
            position++;
            continue;
        }
        uint8_t marker = data[position + 1];
        if (marker == 0xFF)
        {
            position++;
            continue;
        }
        position += 2;
        if (marker == MARKER_EOI)
        {
            break;
        }
        if (marker >= MARKER_RST0 && marker <= MARKER_RST7)
        {
            continue;
        }
        if (position + 2 > len)
        {
            break;
        }
        size_t segment = read_u16(data + position);
        if (segment < 2 || position + segment > len)
        {
            log_error("JPEG: a marker segment runs past the end");
            return false;
        }
        const uint8_t* body = data + position + 2;
        size_t body_len = segment - 2;

        bool ok = true;
        switch (marker)
        {
            case MARKER_DQT:
                ok = read_quantization(decoder, body, body_len);
                break;
            case MARKER_DHT:
                ok = read_huffman(decoder, body, body_len);
                break;
            case MARKER_SOF0:
            case MARKER_SOF1:
            case MARKER_SOF2:
                decoder.progressive = marker == MARKER_SOF2;
                ok = read_frame(decoder, body, body_len);
                break;
            case MARKER_DRI:
                decoder.restart_interval = body_len >= 2 ? read_u16(body) : 0;
                break;
            case MARKER_APP14:
                // Adobe's marker: "Adobe", version, flags, flags, transform.
                if (body_len >= 12 && memcmp(body, "Adobe", 5) == 0)
                {
                    decoder.adobe = true;
                    decoder.adobe_transform = body[11];
                }
                break;
            case MARKER_SOS:
            {
                size_t scan_position = position + segment;
                ok = decoder.frame_seen &&
                     read_scan(decoder, body, body_len, data, len, scan_position);
                if (ok)
                {
                    scanned = true;
                    position = scan_position;
                    continue;
                }
                break;
            }
            default:
                if (marker > MARKER_SOF2 && marker <= 0xCF && marker != MARKER_DHT &&
                    marker != 0xC8 && marker != 0xCC)
                {
                    log_error("JPEG: unsupported kind (SOF marker 0x%02X; lossless and "
                              "arithmetic-coded JPEGs aren't decoded)",
                              marker);
                    return false;
                }
                break;
        }
        if (!ok)
        {
            return false;
        }
        position += segment;
    }

    if (!scanned)
    {
        log_error("JPEG: no image data");
        return false;
    }
    reconstruct(decoder);
    output(decoder, image);
    return true;
}

static uint16_t read_u16(const uint8_t* data)
{
    return (uint16_t)((data[0] << 8) | data[1]);
}

// T.81 B.2.4.1: one or more tables, each 8-bit or 16-bit, in zig-zag order.
static bool read_quantization(Decoder& decoder, const uint8_t* data, size_t len)
{
    size_t position = 0;
    while (position < len)
    {
        int precision = data[position] >> 4;
        int index = data[position] & 15;
        position++;
        size_t size = precision ? 128 : 64;
        if (index > 3 || position + size > len)
        {
            log_error("JPEG: bad quantization table");
            return false;
        }
        for (int i = 0; i < BLOCK_SIZE; i++)
        {
            decoder.quantization[(size_t)index][ZIGZAG[i]] =
                precision ? read_u16(data + position + 2 * (size_t)i) : data[position + (size_t)i];
        }
        position += size;
    }
    return true;
}

// T.81 B.2.4.2 and Annex C: counts of codes of each length 1-16, then the values.
static bool read_huffman(Decoder& decoder, const uint8_t* data, size_t len)
{
    size_t position = 0;
    while (position + 17 <= len)
    {
        int table_class = data[position] >> 4;
        int index = data[position] & 15;
        if (table_class > 1 || index > 3)
        {
            log_error("JPEG: bad Huffman table");
            return false;
        }
        const uint8_t* counts = data + position + 1;
        int total = 0;
        for (int i = 0; i < 16; i++)
        {
            total += counts[i];
        }
        position += 17;
        if (total > 256 || position + (size_t)total > len)
        {
            log_error("JPEG: bad Huffman table");
            return false;
        }

        HuffmanTable& table =
            table_class == 0 ? decoder.dc_tables[(size_t)index] : decoder.ac_tables[(size_t)index];
        table = HuffmanTable{};
        table.defined = true;
        memcpy(table.values.data(), data + position, (size_t)total);
        int32_t code = 0;
        int value_index = 0;
        for (int length = 1; length <= 16; length++)
        {
            int count = counts[length - 1];
            table.first_index[(size_t)length] = value_index;
            table.min_code[(size_t)length] = code;
            table.max_code[(size_t)length] = count > 0 ? code + count - 1 : -1;
            code += count;
            value_index += count;
            code <<= 1;
        }
        table.max_code[17] = INT32_MAX;

        // Every bit pattern starting with a short code maps to it.
        int32_t fast_code = 0;
        int value = 0;
        for (int length = 1; length <= HUFFMAN_FAST_BITS; length++)
        {
            for (int i = 0; i < counts[length - 1]; i++, value++, fast_code++)
            {
                int fill = 1 << (HUFFMAN_FAST_BITS - length);
                int first = fast_code << (HUFFMAN_FAST_BITS - length);
                for (int j = 0; j < fill; j++)
                {
                    table.fast[(size_t)(first + j)] =
                        (uint16_t)((length << 8) | table.values[(size_t)value]);
                }
            }
            fast_code <<= 1;
        }
        position += (size_t)total;
    }
    return true;
}

// T.81 B.2.2: the frame header.
static bool read_frame(Decoder& decoder, const uint8_t* data, size_t len)
{
    if (len < 6 || data[0] != 8)
    {
        log_error("JPEG: only 8-bit samples are supported");
        return false;
    }
    decoder.height = read_u16(data + 1);
    decoder.width = read_u16(data + 3);
    decoder.component_count = data[5];
    int count = decoder.component_count;
    if (decoder.width <= 0 || decoder.height <= 0 || count < 1 || count > MAX_COMPONENTS ||
        len < 6 + 3 * (size_t)count || (int64_t)decoder.width * decoder.height > MAX_PIXELS)
    {
        log_error("JPEG: bad or unsupported frame (%dx%d, %d components)", decoder.width,
                  decoder.height, count);
        return false;
    }

    decoder.max_horizontal = 1;
    decoder.max_vertical = 1;
    for (int i = 0; i < count; i++)
    {
        Component& component = decoder.components[(size_t)i];
        const uint8_t* entry = data + 6 + 3 * i;
        component.id = entry[0];
        component.horizontal = entry[1] >> 4;
        component.vertical = entry[1] & 15;
        component.quantization = entry[2] & 3;
        if (component.horizontal < 1 || component.horizontal > 4 || component.vertical < 1 ||
            component.vertical > 4)
        {
            log_error("JPEG: bad sampling factors");
            return false;
        }
        decoder.max_horizontal = std::max(decoder.max_horizontal, component.horizontal);
        decoder.max_vertical = std::max(decoder.max_vertical, component.vertical);
    }

    int mcu_width = BLOCK * decoder.max_horizontal;
    int mcu_height = BLOCK * decoder.max_vertical;
    decoder.mcus_across = (decoder.width + mcu_width - 1) / mcu_width;
    decoder.mcus_down = (decoder.height + mcu_height - 1) / mcu_height;
    for (int i = 0; i < count; i++)
    {
        Component& component = decoder.components[(size_t)i];
        component.plane_width = decoder.mcus_across * component.horizontal * BLOCK;
        component.plane_height = decoder.mcus_down * component.vertical * BLOCK;
        component.plane.assign((size_t)component.plane_width * (size_t)component.plane_height, 0);
        component.blocks_across = component.plane_width / BLOCK;
        component.blocks_down = component.plane_height / BLOCK;
        component.coefficients.assign(
            (size_t)component.blocks_across * (size_t)component.blocks_down * BLOCK_SIZE, 0);
    }
    decoder.frame_seen = true;
    return true;
}

// T.81 B.2.3 and F.2: one scan of one or more components. position starts at the
// entropy-coded data after the scan header and ends at the marker after it. Damaged data
// leaves the rest of the image grey rather than failing.
static bool read_scan(Decoder& decoder, const uint8_t* header, size_t header_len,
                      const uint8_t* file, size_t file_len, size_t& position)
{
    if (header_len < 1)
    {
        return false;
    }
    int count = header[0];
    if (count < 1 || count > decoder.component_count || header_len < 1 + 2 * (size_t)count + 3)
    {
        log_error("JPEG: bad scan header");
        return false;
    }
    std::array<Component*, MAX_COMPONENTS> scan = {};
    for (int i = 0; i < count; i++)
    {
        int id = header[1 + 2 * i];
        int tables = header[2 + 2 * i];
        for (int j = 0; j < decoder.component_count; j++)
        {
            if (decoder.components[(size_t)j].id == id)
            {
                scan[(size_t)i] = &decoder.components[(size_t)j];
            }
        }
        if (scan[(size_t)i] == nullptr)
        {
            log_error("JPEG: scan names an unknown component");
            return false;
        }
        Component& component = *scan[(size_t)i];
        component.dc_table = (tables >> 4) & 3;
        component.ac_table = tables & 3;
        component.dc_prediction = 0;
    }
    const uint8_t* selection = header + 1 + 2 * count;
    ScanBand band;
    band.start = selection[0];
    band.end = selection[1];
    band.high = selection[2] >> 4;
    band.low = selection[2] & 15;
    if (!decoder.progressive)
    {
        band = ScanBand{};
    }
    else if (band.start > band.end || band.end > 63 || (band.start == 0 && band.end != 0) ||
             (band.start > 0 && count != 1) || band.low > 13)
    {
        log_error("JPEG: bad progressive scan");
        return false;
    }
    decoder.eob_run = 0;

    // The tables the scan uses must be defined: DC first passes use only DC tables, AC passes
    // only AC tables, sequential scans both.
    bool uses_dc = band.start == 0 && band.high == 0;
    bool uses_ac = band.end > 0;
    for (int i = 0; i < count; i++)
    {
        const Component& component = *scan[(size_t)i];
        if ((uses_dc && !decoder.dc_tables[(size_t)component.dc_table].defined) ||
            (uses_ac && !decoder.ac_tables[(size_t)component.ac_table].defined))
        {
            log_error("JPEG: scan uses an undefined Huffman table");
            return false;
        }
    }

    JpegBitReader reader;
    reader.data = file;
    reader.len = file_len;
    reader.position = position;
    int interval = decoder.restart_interval;
    int done = 0;
    bool damaged = false;
    if (count == 1)
    {
        // Non-interleaved: the component's own blocks, row by row (T.81 A.2.2).
        Component& component = *scan[0];
        int samples_across = (decoder.width * component.horizontal + decoder.max_horizontal - 1) /
                             decoder.max_horizontal;
        int samples_down = (decoder.height * component.vertical + decoder.max_vertical - 1) /
                           decoder.max_vertical;
        int blocks_across = (samples_across + BLOCK - 1) / BLOCK;
        int blocks_down = (samples_down + BLOCK - 1) / BLOCK;
        for (int block_y = 0; block_y < blocks_down && !damaged; block_y++)
        {
            for (int block_x = 0; block_x < blocks_across && !damaged; block_x++)
            {
                if (interval > 0 && done > 0 && done % interval == 0)
                {
                    restart(reader, decoder);
                }
                damaged = !decode_block(decoder, reader, component, block_x, block_y, band);
                done++;
            }
        }
    }
    else
    {
        // Interleaved: MCU by MCU, each component's horizontal x vertical blocks (A.2.3).
        for (int mcu_y = 0; mcu_y < decoder.mcus_down && !damaged; mcu_y++)
        {
            for (int mcu_x = 0; mcu_x < decoder.mcus_across && !damaged; mcu_x++)
            {
                if (interval > 0 && done > 0 && done % interval == 0)
                {
                    restart(reader, decoder);
                }
                for (int i = 0; i < count && !damaged; i++)
                {
                    Component& component = *scan[(size_t)i];
                    for (int v = 0; v < component.vertical && !damaged; v++)
                    {
                        for (int h = 0; h < component.horizontal && !damaged; h++)
                        {
                            damaged = !decode_block(decoder, reader, component,
                                                    mcu_x * component.horizontal + h,
                                                    mcu_y * component.vertical + v, band);
                        }
                    }
                }
                done++;
            }
        }
    }
    if (damaged)
    {
        log_warning("JPEG: damaged image data; the rest of the image is left grey");
    }

    // The next marker: 0xFF followed by neither a stuffed zero nor a restart marker.
    size_t next = reader.position;
    while (next + 1 < file_len &&
           !(file[next] == 0xFF && file[next + 1] != 0x00 &&
             !(file[next + 1] >= MARKER_RST0 && file[next + 1] <= MARKER_RST7)))
    {
        next++;
    }
    position = next;
    return true;
}

// Tops the buffer up to at least 25 bits, a byte at a time. A stuffed 0xFF 0x00 is one 0xFF
// byte (T.81 F.1.2.3); at a marker the data of the segment has ended and zeros are read.
static void fill_bits(JpegBitReader& reader)
{
    while (reader.count <= 24)
    {
        uint32_t byte = 0;
        if (reader.position < reader.len)
        {
            byte = reader.data[reader.position];
            if (byte == 0xFF)
            {
                uint8_t next =
                    reader.position + 1 < reader.len ? reader.data[reader.position + 1] : 0;
                if (next == 0x00)
                {
                    reader.position += 2;
                }
                else
                {
                    byte = 0; // a marker: not consumed
                }
            }
            else
            {
                reader.position++;
            }
        }
        reader.buffer |= byte << (24 - reader.count);
        reader.count += 8;
    }
}

// The next count bits (1-16) without using them.
static int peek_bits(JpegBitReader& reader, int count)
{
    if (reader.count < count)
    {
        fill_bits(reader);
    }
    return (int)(reader.buffer >> (32 - count));
}

static void skip_bits(JpegBitReader& reader, int count)
{
    reader.buffer <<= count;
    reader.count -= count;
}

static int read_bit(JpegBitReader& reader)
{
    return read_bits(reader, 1);
}

static int read_bits(JpegBitReader& reader, int count)
{
    if (count == 0)
    {
        return 0;
    }
    int value = peek_bits(reader, count);
    skip_bits(reader, count);
    return value;
}

// T.81 F.2.2.3: codes up to HUFFMAN_FAST_BITS long come straight from the table's lookup;
// longer ones are matched length by length against the code ranges.
static int decode_huffman(JpegBitReader& reader, const HuffmanTable& table)
{
    int bits = peek_bits(reader, 16);
    uint16_t fast = table.fast[(size_t)(bits >> (16 - HUFFMAN_FAST_BITS))];
    if (fast != 0)
    {
        skip_bits(reader, fast >> 8);
        return fast & 0xFF;
    }
    for (int length = HUFFMAN_FAST_BITS + 1; length <= 16; length++)
    {
        int32_t code = bits >> (16 - length);
        if (code <= table.max_code[(size_t)length])
        {
            int index =
                table.first_index[(size_t)length] + (code - table.min_code[(size_t)length]);
            skip_bits(reader, length);
            return index >= 0 && index < 256 ? table.values[(size_t)index] : -1;
        }
    }
    return -1;
}

// T.81 F.2.2.1: a size-bit value whose top bit is 0 is negative.
static int extend(int value, int size)
{
    if (size == 0)
    {
        return 0;
    }
    return value < (1 << (size - 1)) ? value - (1 << size) + 1 : value;
}

// One block's part of a scan, into its quantized coefficients: everything at once for a
// sequential file, or one of the four kinds of progressive scan (T.81 G.1.2).
static bool decode_block(Decoder& decoder, JpegBitReader& reader, Component& component,
                         int block_x, int block_y, const ScanBand& band)
{
    if (block_x >= component.blocks_across || block_y >= component.blocks_down)
    {
        return true;
    }
    int16_t* block =
        &component
             .coefficients[((size_t)block_y * (size_t)component.blocks_across + (size_t)block_x) *
                           BLOCK_SIZE];
    if (!decoder.progressive)
    {
        return decode_sequential(decoder, reader, component, block);
    }
    if (band.start == 0)
    {
        if (band.high == 0)
        {
            return decode_dc_first(reader, decoder, component, block, band.low);
        }
        // DC refinement: one more bit of the DC coefficient (G.1.2.1).
        if (read_bit(reader))
        {
            block[0] = (int16_t)(block[0] | (1 << band.low));
        }
        return true;
    }
    return band.high == 0 ? decode_ac_first(decoder, reader, component, block, band)
                          : decode_ac_refine(decoder, reader, component, block, band);
}

// T.81 F.2.2: DC difference, then AC run/size pairs.
static bool decode_sequential(Decoder& decoder, JpegBitReader& reader, Component& component,
                              int16_t* block)
{
    if (!decode_dc_first(reader, decoder, component, block, 0))
    {
        return false;
    }
    const HuffmanTable& ac = decoder.ac_tables[(size_t)component.ac_table];
    int k = 1;
    while (k < BLOCK_SIZE)
    {
        int symbol = decode_huffman(reader, ac);
        if (symbol < 0)
        {
            return false;
        }
        int run = symbol >> 4;
        int bits = symbol & 15;
        if (bits == 0)
        {
            if (run != 15)
            {
                break; // end of block
            }
            k += 16; // sixteen zeros
            continue;
        }
        k += run;
        if (k >= BLOCK_SIZE)
        {
            return false;
        }
        block[ZIGZAG[k]] = (int16_t)extend(read_bits(reader, bits), bits);
        k++;
    }
    return true;
}

// T.81 F.2.2.1 and G.1.2.1: the DC difference from the previous block of the component,
// shifted up by the scan's low bit.
static bool decode_dc_first(JpegBitReader& reader, const Decoder& decoder, Component& component,
                            int16_t* block, int low)
{
    int size = decode_huffman(reader, decoder.dc_tables[(size_t)component.dc_table]);
    if (size < 0 || size > 11)
    {
        return false;
    }
    component.dc_prediction += extend(read_bits(reader, size), size);
    block[0] = (int16_t)(component.dc_prediction * (1 << low));
    return true;
}

// T.81 G.1.2.2: the first pass over a band of AC coefficients. A run of empty blocks
// (EOBRUN) may cover this block and the next ones.
static bool decode_ac_first(Decoder& decoder, JpegBitReader& reader, const Component& component,
                            int16_t* block, const ScanBand& band)
{
    if (decoder.eob_run > 0)
    {
        decoder.eob_run--;
        return true;
    }
    const HuffmanTable& ac = decoder.ac_tables[(size_t)component.ac_table];
    for (int k = band.start; k <= band.end; k++)
    {
        int symbol = decode_huffman(reader, ac);
        if (symbol < 0)
        {
            return false;
        }
        int run = symbol >> 4;
        int bits = symbol & 15;
        if (bits != 0)
        {
            k += run;
            if (k > band.end)
            {
                return false;
            }
            block[ZIGZAG[k]] = (int16_t)(extend(read_bits(reader, bits), bits) * (1 << band.low));
            continue;
        }
        if (run == 15)
        {
            k += 15; // sixteen zeros (the loop adds the last one)
            continue;
        }
        decoder.eob_run = (1 << run) - 1;
        if (run > 0)
        {
            decoder.eob_run += read_bits(reader, run);
        }
        break;
    }
    return true;
}

// T.81 G.1.2.3: a refinement pass: one more bit for coefficients already non-zero, and new
// coefficients of magnitude 1 placed among the zero ones.
static bool decode_ac_refine(Decoder& decoder, JpegBitReader& reader, const Component& component,
                             int16_t* block, const ScanBand& band)
{
    int positive = 1 << band.low;
    int negative = -positive;
    int k = band.start;
    const HuffmanTable& ac = decoder.ac_tables[(size_t)component.ac_table];

    if (decoder.eob_run == 0)
    {
        for (; k <= band.end; k++)
        {
            int symbol = decode_huffman(reader, ac);
            if (symbol < 0)
            {
                return false;
            }
            int run = symbol >> 4;
            int bits = symbol & 15;
            int value = 0;
            if (bits != 0)
            {
                value = read_bit(reader) ? positive : negative;
            }
            else if (run != 15)
            {
                decoder.eob_run = 1 << run;
                if (run > 0)
                {
                    decoder.eob_run += read_bits(reader, run);
                }
                break;
            }

            // Past run zero coefficients (refining the non-zero ones on the way) to where the
            // new value goes.
            while (k <= band.end)
            {
                int16_t& coefficient = block[ZIGZAG[k]];
                if (coefficient != 0)
                {
                    if (read_bit(reader) && (coefficient & positive) == 0)
                    {
                        coefficient =
                            (int16_t)(coefficient + (coefficient >= 0 ? positive : negative));
                    }
                }
                else
                {
                    if (run == 0)
                    {
                        break;
                    }
                    run--;
                }
                k++;
            }
            if (value != 0 && k <= band.end)
            {
                block[ZIGZAG[k]] = (int16_t)value;
            }
        }
    }

    if (decoder.eob_run > 0)
    {
        // In a run of empty blocks: only the non-zero coefficients get their bit.
        for (; k <= band.end; k++)
        {
            int16_t& coefficient = block[ZIGZAG[k]];
            if (coefficient != 0 && read_bit(reader) && (coefficient & positive) == 0)
            {
                coefficient = (int16_t)(coefficient + (coefficient >= 0 ? positive : negative));
            }
        }
        decoder.eob_run--;
    }
    return true;
}

// Every block's coefficients dequantized and transformed into its component's samples.
static void reconstruct(Decoder& decoder)
{
    for (int i = 0; i < decoder.component_count; i++)
    {
        Component& component = decoder.components[(size_t)i];
        const std::array<uint16_t, BLOCK_SIZE>& quantization =
            decoder.quantization[(size_t)component.quantization];
        for (int block_y = 0; block_y < component.blocks_down; block_y++)
        {
            for (int block_x = 0; block_x < component.blocks_across; block_x++)
            {
                const int16_t* block =
                    &component.coefficients[((size_t)block_y * (size_t)component.blocks_across +
                                             (size_t)block_x) *
                                            BLOCK_SIZE];
                int values[BLOCK_SIZE];
                for (int j = 0; j < BLOCK_SIZE; j++)
                {
                    values[j] = block[j] * quantization[(size_t)j];
                }
                size_t offset = (size_t)block_y * BLOCK * (size_t)component.plane_width +
                                (size_t)block_x * BLOCK;
                inverse_dct(decoder, values, &component.plane[offset], component.plane_width);
            }
        }
    }
}

// T.81 A.3.3: the 2-D inverse DCT, done as rows then columns, plus the level shift of 128.
static void inverse_dct(const Decoder& decoder, const int* coefficients, uint8_t* out, int stride)
{
    // Most blocks have few coefficients: a block with only DC is one flat value (C(0)^2 / 4 =
    // 1/8), and all-zero rows add nothing.
    bool only_dc = true;
    for (int i = 1; i < BLOCK_SIZE && only_dc; i++)
    {
        only_dc = coefficients[i] == 0;
    }
    if (only_dc)
    {
        uint8_t value = clamp_byte(coefficients[0] / 8.0 + 128.0);
        for (int y = 0; y < BLOCK; y++)
        {
            memset(out + (size_t)y * (size_t)stride, value, BLOCK);
        }
        return;
    }

    double rows[BLOCK_SIZE];
    for (int v = 0; v < BLOCK; v++)
    {
        const int* row = &coefficients[v * BLOCK];
        bool empty = true;
        for (int u = 0; u < BLOCK && empty; u++)
        {
            empty = row[u] == 0;
        }
        if (empty)
        {
            for (int x = 0; x < BLOCK; x++)
            {
                rows[v * BLOCK + x] = 0.0;
            }
            continue;
        }
        for (int x = 0; x < BLOCK; x++)
        {
            double sum = 0.0;
            for (int u = 0; u < BLOCK; u++)
            {
                sum += decoder.cosines[x][u] * coefficients[v * BLOCK + u];
            }
            rows[v * BLOCK + x] = sum;
        }
    }
    for (int x = 0; x < BLOCK; x++)
    {
        for (int y = 0; y < BLOCK; y++)
        {
            double sum = 0.0;
            for (int v = 0; v < BLOCK; v++)
            {
                sum += decoder.cosines[y][v] * rows[v * BLOCK + x];
            }
            out[(size_t)y * (size_t)stride + (size_t)x] = clamp_byte(sum + 128.0);
        }
    }
}

// T.81 F.2.2.5 and E.2.4: at a restart marker the bit buffer is dropped, the marker skipped
// and the DC predictions reset.
static void restart(JpegBitReader& reader, Decoder& decoder)
{
    reader.count = 0;
    reader.buffer = 0;
    while (reader.position + 1 < reader.len)
    {
        if (reader.data[reader.position] == 0xFF &&
            reader.data[reader.position + 1] >= MARKER_RST0 &&
            reader.data[reader.position + 1] <= MARKER_RST7)
        {
            reader.position += 2;
            break;
        }
        reader.position++;
    }
    for (int i = 0; i < decoder.component_count; i++)
    {
        decoder.components[(size_t)i].dc_prediction = 0;
    }
    decoder.eob_run = 0;
}

// Upsamples each component to the full size and converts the colours.
static void output(const Decoder& decoder, JpegImage& image)
{
    int count = decoder.component_count;
    image.width = decoder.width;
    image.height = decoder.height;
    image.components = count;
    image.samples.assign((size_t)decoder.width * (size_t)decoder.height * (size_t)count, 0);

    // JFIF files and Adobe files with transform 1 hold YCbCr; Adobe transform 2 is YCCK.
    bool ycc = (count == 3 && (!decoder.adobe || decoder.adobe_transform != 0)) ||
               (count == 4 && decoder.adobe && decoder.adobe_transform == 2);
    for (int y = 0; y < decoder.height; y++)
    {
        for (int x = 0; x < decoder.width; x++)
        {
            uint8_t values[MAX_COMPONENTS] = {};
            for (int i = 0; i < count; i++)
            {
                values[i] = sample_component(decoder, decoder.components[(size_t)i], x, y);
            }
            if (ycc)
            {
                // JFIF / ITU-R BT.601 conversion.
                double luma = values[0];
                double blue = values[1] - 128.0;
                double red = values[2] - 128.0;
                values[0] = clamp_byte(luma + 1.402 * red);
                values[1] = clamp_byte(luma - 0.344136 * blue - 0.714136 * red);
                values[2] = clamp_byte(luma + 1.772 * blue);
                if (count == 4)
                {
                    values[0] = (uint8_t)(255 - values[0]);
                    values[1] = (uint8_t)(255 - values[1]);
                    values[2] = (uint8_t)(255 - values[2]);
                }
            }
            uint8_t* out =
                &image.samples[((size_t)y * (size_t)decoder.width + (size_t)x) * (size_t)count];
            memcpy(out, values, (size_t)count);
        }
    }
}

// A component's value at a full-size pixel. Subsampled components are interpolated between
// their sample centres (bilinear), as most decoders do, rather than repeated in blocks.
static uint8_t sample_component(const Decoder& decoder, const Component& component, int x, int y)
{
    const std::vector<uint8_t>& plane = component.plane;
    size_t stride = (size_t)component.plane_width;
    if (component.horizontal == decoder.max_horizontal &&
        component.vertical == decoder.max_vertical)
    {
        return plane[(size_t)y * stride + (size_t)x];
    }
    // The component's real extent (the plane is padded to whole MCUs).
    int last_x = (decoder.width * component.horizontal + decoder.max_horizontal - 1) /
                     decoder.max_horizontal -
                 1;
    int last_y =
        (decoder.height * component.vertical + decoder.max_vertical - 1) / decoder.max_vertical -
        1;
    double plane_x = (x + 0.5) * component.horizontal / decoder.max_horizontal - 0.5;
    double plane_y = (y + 0.5) * component.vertical / decoder.max_vertical - 0.5;
    plane_x = std::clamp(plane_x, 0.0, (double)last_x);
    plane_y = std::clamp(plane_y, 0.0, (double)last_y);
    int x0 = (int)plane_x;
    int y0 = (int)plane_y;
    int x1 = std::min(x0 + 1, last_x);
    int y1 = std::min(y0 + 1, last_y);
    double fraction_x = plane_x - x0;
    double fraction_y = plane_y - y0;
    double top = plane[(size_t)y0 * stride + (size_t)x0] * (1.0 - fraction_x) +
                 plane[(size_t)y0 * stride + (size_t)x1] * fraction_x;
    double bottom = plane[(size_t)y1 * stride + (size_t)x0] * (1.0 - fraction_x) +
                    plane[(size_t)y1 * stride + (size_t)x1] * fraction_x;
    return clamp_byte(top * (1.0 - fraction_y) + bottom * fraction_y);
}

static uint8_t clamp_byte(double value)
{
    if (value <= 0.0)
    {
        return 0;
    }
    if (value >= 255.0)
    {
        return 255;
    }
    return (uint8_t)(value + 0.5);
}
