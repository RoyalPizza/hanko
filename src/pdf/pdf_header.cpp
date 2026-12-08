#include "pdf/pdf_header.hpp"

#include <cstring>

constexpr size_t HEADER_SEARCH_LEN = 1024;
constexpr char HEADER_MARKER[] = "%PDF-";
constexpr size_t HEADER_MARKER_LEN = sizeof(HEADER_MARKER) - 1;

static bool is_digit(uint8_t c);

bool pdf_header_parse(const std::vector<uint8_t>& data, PdfVersion& version)
{
    // ISO 32000-1 §7.5.2: "%PDF-" followed by the version, e.g. "%PDF-1.7".
    size_t version_len = 3;
    size_t search_end = data.size();
    if (search_end > HEADER_SEARCH_LEN)
    {
        search_end = HEADER_SEARCH_LEN;
    }

    for (size_t i = 0; i + HEADER_MARKER_LEN + version_len <= search_end; i++)
    {
        if (memcmp(&data[i], HEADER_MARKER, HEADER_MARKER_LEN) != 0)
        {
            continue;
        }

        const uint8_t* text = &data[i + HEADER_MARKER_LEN];
        if (!is_digit(text[0]) || text[1] != '.' || !is_digit(text[2]))
        {
            return false;
        }

        version.major = text[0] - '0';
        version.minor = text[2] - '0';
        return true;
    }

    return false;
}

static bool is_digit(uint8_t c)
{
    return c >= '0' && c <= '9';
}
