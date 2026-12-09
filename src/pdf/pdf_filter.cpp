#include "pdf/pdf_filter.hpp"

#include "compress/inflate.hpp"
#include "image/jpeg.hpp"

#include <algorithm>
#include <cstdlib>

constexpr int64_t PREDICTOR_NONE = 1;
constexpr int64_t PREDICTOR_TIFF = 2;
constexpr int64_t PREDICTOR_PNG_FIRST = 10;
constexpr int64_t MAX_COLUMNS = 1 << 24;
constexpr int LZW_CLEAR = 256;
constexpr int LZW_END = 257;
constexpr int LZW_FIRST_CODE = 258;
constexpr int LZW_TABLE_SIZE = 4096;

struct Predictor
{
    int64_t predictor = PREDICTOR_NONE;
    int64_t colors = 1;
    int64_t bits_per_component = 8;
    int64_t columns = 1;
};

static PdfFilterResult flate_decode(const PdfObject* parameters, const std::vector<uint8_t>& in,
                                    std::vector<uint8_t>& out);
static bool read_predictor(const PdfObject* parameters, Predictor& predictor);
static bool apply_png_predictor(const Predictor& predictor, std::vector<uint8_t>& data);
static bool apply_tiff_predictor(const Predictor& predictor, std::vector<uint8_t>& data);
static uint8_t paeth(int left, int up, int up_left);
static PdfFilterResult apply_predictor(const PdfObject* parameters, bool complete,
                                       std::vector<uint8_t>& data);
static PdfFilterResult ascii_hex_decode(const std::vector<uint8_t>& in, std::vector<uint8_t>& out);
static PdfFilterResult ascii85_decode(const std::vector<uint8_t>& in, std::vector<uint8_t>& out);
static PdfFilterResult lzw_decode(const PdfObject* parameters, const std::vector<uint8_t>& in,
                                  std::vector<uint8_t>& out);
static PdfFilterResult run_length_decode(const std::vector<uint8_t>& in,
                                         std::vector<uint8_t>& out);
static bool is_white_space(uint8_t c);

PdfFilterResult pdf_filter_apply(std::string_view filter, const PdfObject* parameters,
                                 const std::vector<uint8_t>& in, std::vector<uint8_t>& out)
{
    // "Fl" is the abbreviation used in inline images (§8.9.7).
    if (filter == "FlateDecode" || filter == "Fl")
    {
        return flate_decode(parameters, in, out);
    }
    // §7.4.8: a JPEG file. Decoded to its samples, 8 bits per component, which is what the
    // image's dictionary then describes.
    if (filter == "DCTDecode" || filter == "DCT")
    {
        JpegImage image;
        if (!jpeg_decode(in.data(), in.size(), image))
        {
            return PdfFilterResult::FAILED;
        }
        out = std::move(image.samples);
        return PdfFilterResult::OK;
    }
    // The short names are inline-image abbreviations (§8.9.7, Table 94).
    if (filter == "ASCIIHexDecode" || filter == "AHx")
    {
        return ascii_hex_decode(in, out);
    }
    if (filter == "ASCII85Decode" || filter == "A85")
    {
        return ascii85_decode(in, out);
    }
    if (filter == "LZWDecode" || filter == "LZW")
    {
        return lzw_decode(parameters, in, out);
    }
    if (filter == "RunLengthDecode" || filter == "RL")
    {
        return run_length_decode(in, out);
    }

    return PdfFilterResult::UNSUPPORTED;
}

static PdfFilterResult flate_decode(const PdfObject* parameters, const std::vector<uint8_t>& in,
                                    std::vector<uint8_t>& out)
{
    bool complete = inflate_zlib(in.data(), in.size(), out);
    if (!complete && out.empty())
    {
        return PdfFilterResult::FAILED;
    }
    return apply_predictor(parameters, complete, out);
}

// §7.4.4.4: Flate and LZW data may be predicted; undone here. complete: the data before it
// was whole (DAMAGED otherwise).
static PdfFilterResult apply_predictor(const PdfObject* parameters, bool complete,
                                       std::vector<uint8_t>& out)
{
    Predictor predictor;
    if (!read_predictor(parameters, predictor))
    {
        return PdfFilterResult::FAILED;
    }

    // A row longer than all the data means broken parameters; refuse before allocating rows.
    bool uses_rows =
        predictor.predictor == PREDICTOR_TIFF || predictor.predictor >= PREDICTOR_PNG_FIRST;
    uint64_t row_bits = (uint64_t)predictor.columns * (uint64_t)predictor.colors *
                        (uint64_t)predictor.bits_per_component;
    if (uses_rows && (row_bits + 7) / 8 > (uint64_t)out.size())
    {
        return PdfFilterResult::FAILED;
    }

    bool predicted = true;
    if (predictor.predictor == PREDICTOR_TIFF)
    {
        predicted = apply_tiff_predictor(predictor, out);
    }
    else if (predictor.predictor >= PREDICTOR_PNG_FIRST)
    {
        predicted = apply_png_predictor(predictor, out);
    }

    if (!predicted)
    {
        return PdfFilterResult::UNSUPPORTED;
    }

    return complete ? PdfFilterResult::OK : PdfFilterResult::DAMAGED;
}

// §7.4.4.4, Table 8.
static bool read_predictor(const PdfObject* parameters, Predictor& predictor)
{
    if (parameters == nullptr || parameters->type != PdfType::DICTIONARY)
    {
        return true;
    }

    pdf_get_int(pdf_dictionary_get(*parameters, "Predictor"), predictor.predictor);
    pdf_get_int(pdf_dictionary_get(*parameters, "Colors"), predictor.colors);
    pdf_get_int(pdf_dictionary_get(*parameters, "BitsPerComponent"), predictor.bits_per_component);
    pdf_get_int(pdf_dictionary_get(*parameters, "Columns"), predictor.columns);

    bool valid_bits = predictor.bits_per_component == 1 || predictor.bits_per_component == 2 ||
                      predictor.bits_per_component == 4 || predictor.bits_per_component == 8 ||
                      predictor.bits_per_component == 16;
    return valid_bits && predictor.colors >= 1 && predictor.colors <= 32 &&
           predictor.columns >= 1 && predictor.columns <= MAX_COLUMNS;
}

// PNG predictors (RFC 2083 §6): each row starts with a filter-type byte, and the row is
// encoded relative to the byte one pixel to the left and the byte above.
static bool apply_png_predictor(const Predictor& predictor, std::vector<uint8_t>& data)
{
    size_t bits_per_pixel = (size_t)(predictor.colors * predictor.bits_per_component);
    size_t row_len = ((size_t)predictor.columns * bits_per_pixel + 7) / 8;
    size_t pixel_len = (bits_per_pixel + 7) / 8;

    std::vector<uint8_t> result;
    std::vector<uint8_t> previous(row_len, 0);
    std::vector<uint8_t> row(row_len, 0);
    size_t position = 0;

    while (position < data.size())
    {
        uint8_t type = data[position++];
        size_t available = data.size() - position;
        size_t len = available < row_len ? available : row_len;
        for (size_t i = 0; i < row_len; i++)
        {
            row[i] = i < len ? data[position + i] : 0;
        }
        position += len;

        for (size_t i = 0; i < row_len; i++)
        {
            int left = i >= pixel_len ? row[i - pixel_len] : 0;
            int up = previous[i];
            int up_left = i >= pixel_len ? previous[i - pixel_len] : 0;
            switch (type)
            {
                case 0:
                    break;
                case 1:
                    row[i] = (uint8_t)(row[i] + left);
                    break;
                case 2:
                    row[i] = (uint8_t)(row[i] + up);
                    break;
                case 3:
                    row[i] = (uint8_t)(row[i] + (left + up) / 2);
                    break;
                case 4:
                    row[i] = (uint8_t)(row[i] + paeth(left, up, up_left));
                    break;
                default:
                    return false;
            }
        }

        result.insert(result.end(), row.begin(), row.begin() + (ptrdiff_t)len);
        previous = row;
    }

    data = result;
    return true;
}

// TIFF predictor 2: each component is stored as the difference from the same component of the
// pixel to its left. Only 8 bits per component is implemented.
static bool apply_tiff_predictor(const Predictor& predictor, std::vector<uint8_t>& data)
{
    if (predictor.bits_per_component != 8)
    {
        return false;
    }

    size_t colors = (size_t)predictor.colors;
    size_t row_len = (size_t)predictor.columns * colors;
    for (size_t row_start = 0; row_start < data.size(); row_start += row_len)
    {
        size_t row_end = row_start + row_len < data.size() ? row_start + row_len : data.size();
        for (size_t i = row_start + colors; i < row_end; i++)
        {
            data[i] = (uint8_t)(data[i] + data[i - colors]);
        }
    }

    return true;
}

static uint8_t paeth(int left, int up, int up_left)
{
    int estimate = left + up - up_left;
    int distance_left = abs(estimate - left);
    int distance_up = abs(estimate - up);
    int distance_up_left = abs(estimate - up_left);
    if (distance_left <= distance_up && distance_left <= distance_up_left)
    {
        return (uint8_t)left;
    }
    if (distance_up <= distance_up_left)
    {
        return (uint8_t)up;
    }
    return (uint8_t)up_left;
}

// §7.4.2: pairs of hex digits, white space ignored, '>' ends the data; an odd last digit is
// followed by an implied 0.
static PdfFilterResult ascii_hex_decode(const std::vector<uint8_t>& in, std::vector<uint8_t>& out)
{
    out.clear();
    int high = -1;
    bool ended = false;
    for (uint8_t c : in)
    {
        if (c == '>')
        {
            ended = true;
            break;
        }
        if (is_white_space(c))
        {
            continue;
        }
        int digit = c >= '0' && c <= '9'   ? c - '0'
                    : c >= 'a' && c <= 'f' ? c - 'a' + 10
                    : c >= 'A' && c <= 'F' ? c - 'A' + 10
                                           : -1;
        if (digit < 0)
        {
            return out.empty() ? PdfFilterResult::FAILED : PdfFilterResult::DAMAGED;
        }
        if (high < 0)
        {
            high = digit;
        }
        else
        {
            out.push_back((uint8_t)(high * 16 + digit));
            high = -1;
        }
    }
    if (high >= 0)
    {
        out.push_back((uint8_t)(high * 16));
    }
    return ended ? PdfFilterResult::OK : PdfFilterResult::DAMAGED;
}

// §7.4.3: groups of 5 characters '!'-'u' are 4 bytes in base 85; 'z' is four zero bytes; a
// last group of n characters gives n-1 bytes; "~>" ends the data.
static PdfFilterResult ascii85_decode(const std::vector<uint8_t>& in, std::vector<uint8_t>& out)
{
    out.clear();
    uint32_t group[5] = {};
    int count = 0;
    bool ended = false;
    for (size_t i = 0; i < in.size(); i++)
    {
        uint8_t c = in[i];
        if (c == '~')
        {
            ended = true;
            break;
        }
        if (is_white_space(c))
        {
            continue;
        }
        if (c == 'z' && count == 0)
        {
            out.insert(out.end(), 4, 0);
            continue;
        }
        if (c < '!' || c > 'u')
        {
            return out.empty() ? PdfFilterResult::FAILED : PdfFilterResult::DAMAGED;
        }
        group[count++] = (uint32_t)(c - '!');
        if (count == 5)
        {
            uint64_t value = 0;
            for (int j = 0; j < 5; j++)
            {
                value = value * 85 + group[j];
            }
            if (value > 0xFFFFFFFFull)
            {
                return PdfFilterResult::DAMAGED;
            }
            for (int shift = 24; shift >= 0; shift -= 8)
            {
                out.push_back((uint8_t)(value >> shift));
            }
            count = 0;
        }
    }
    if (count == 1)
    {
        return PdfFilterResult::DAMAGED; // a single character can't be a group
    }
    if (count > 1)
    {
        // The missing characters count as 'u' (84), and only count-1 bytes are kept.
        uint64_t value = 0;
        for (int j = 0; j < 5; j++)
        {
            value = value * 85 + (j < count ? group[j] : 84);
        }
        for (int j = 0; j < count - 1; j++)
        {
            out.push_back((uint8_t)(value >> (24 - 8 * j)));
        }
    }
    return ended ? PdfFilterResult::OK : PdfFilterResult::DAMAGED;
}

// §7.4.4: variable-length codes from 9 to 12 bits, most significant bit first; 256 clears the
// table, 257 ends the data. /EarlyChange 1 (the default) widens the codes one entry early.
static PdfFilterResult lzw_decode(const PdfObject* parameters, const std::vector<uint8_t>& in,
                                  std::vector<uint8_t>& out)
{
    int64_t early = 1;
    if (parameters != nullptr && parameters->type == PdfType::DICTIONARY)
    {
        pdf_get_int(pdf_dictionary_get(*parameters, "EarlyChange"), early);
    }
    out.clear();

    // Each entry is its previous entry plus one byte, so the table is two arrays.
    std::vector<int> prefix(LZW_TABLE_SIZE, -1);
    std::vector<uint8_t> suffix(LZW_TABLE_SIZE, 0);
    std::vector<int> length(LZW_TABLE_SIZE, 1);
    for (int i = 0; i < 256; i++)
    {
        suffix[(size_t)i] = (uint8_t)i;
    }
    int next = LZW_FIRST_CODE;
    int width = 9;
    int previous = -1;
    uint32_t buffer = 0;
    int bits = 0;
    size_t position = 0;
    bool ended = false;
    std::vector<uint8_t> entry;

    while (true)
    {
        while (bits < width && position < in.size())
        {
            buffer = (buffer << 8) | in[position++];
            bits += 8;
        }
        if (bits < width)
        {
            break;
        }
        int code = (int)((buffer >> (bits - width)) & ((1u << width) - 1));
        bits -= width;

        if (code == LZW_CLEAR)
        {
            next = LZW_FIRST_CODE;
            width = 9;
            previous = -1;
            continue;
        }
        if (code == LZW_END)
        {
            ended = true;
            break;
        }
        if (code > next || (code == next && previous < 0))
        {
            return out.empty() ? PdfFilterResult::FAILED : PdfFilterResult::DAMAGED;
        }

        // The entry for code (or, for the code being defined, previous + its first byte).
        int walk = code == next ? previous : code;
        entry.clear();
        while (walk >= 0)
        {
            entry.push_back(suffix[(size_t)walk]);
            walk = prefix[(size_t)walk];
        }
        std::reverse(entry.begin(), entry.end());
        if (code == next)
        {
            entry.push_back(entry[0]);
        }
        out.insert(out.end(), entry.begin(), entry.end());

        if (previous >= 0 && next < LZW_TABLE_SIZE)
        {
            prefix[(size_t)next] = previous;
            suffix[(size_t)next] = entry[0];
            next++;
        }
        previous = code;
        if (next + (int)early >= (1 << width) && width < 12)
        {
            width++;
        }
    }
    return apply_predictor(parameters, ended, out);
}

// §7.4.5: a length byte n, then n+1 bytes copied (n < 128) or one byte repeated 257-n times
// (n > 128); 128 ends the data.
static PdfFilterResult run_length_decode(const std::vector<uint8_t>& in, std::vector<uint8_t>& out)
{
    out.clear();
    size_t position = 0;
    while (position < in.size())
    {
        uint8_t n = in[position++];
        if (n == 128)
        {
            return PdfFilterResult::OK;
        }
        if (n < 128)
        {
            size_t count = (size_t)n + 1;
            if (position + count > in.size())
            {
                out.insert(out.end(), in.begin() + (ptrdiff_t)position, in.end());
                return PdfFilterResult::DAMAGED;
            }
            out.insert(out.end(), in.begin() + (ptrdiff_t)position,
                       in.begin() + (ptrdiff_t)(position + count));
            position += count;
            continue;
        }
        if (position >= in.size())
        {
            return PdfFilterResult::DAMAGED;
        }
        out.insert(out.end(), (size_t)(257 - n), in[position++]);
    }
    return PdfFilterResult::DAMAGED;
}

// §7.2.2, Table 1.
static bool is_white_space(uint8_t c)
{
    return c == 0 || c == 9 || c == 10 || c == 12 || c == 13 || c == 32;
}
