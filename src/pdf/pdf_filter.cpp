#include "pdf/pdf_filter.hpp"

#include "compress/inflate.hpp"

#include <cstdlib>

constexpr int64_t PREDICTOR_NONE = 1;
constexpr int64_t PREDICTOR_TIFF = 2;
constexpr int64_t PREDICTOR_PNG_FIRST = 10;
constexpr int64_t MAX_COLUMNS = 1 << 24;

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

PdfFilterResult pdf_filter_apply(std::string_view filter, const PdfObject* parameters,
                                 const std::vector<uint8_t>& in, std::vector<uint8_t>& out)
{
    // "Fl" is the abbreviation used in inline images (§8.9.7).
    if (filter == "FlateDecode" || filter == "Fl")
    {
        return flate_decode(parameters, in, out);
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
