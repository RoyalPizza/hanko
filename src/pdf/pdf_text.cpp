#include "pdf/pdf_text.hpp"

#include "font/font_encoding.hpp"
#include "utf8.hpp"

#include <cstdint>
#include <vector>

constexpr uint32_t SURROGATE_HIGH_FIRST = 0xD800;
constexpr uint32_t SURROGATE_LOW_FIRST = 0xDC00;
constexpr uint32_t SURROGATE_LAST = 0xDFFF;
constexpr uint32_t FIRST_SUPPLEMENTARY = 0x10000;

std::string pdf_text_to_utf8(const std::string& bytes)
{
    std::string out;
    size_t size = bytes.size();
    const uint8_t* data = (const uint8_t*)bytes.data();

    if (size >= 2 && data[0] == 0xFE && data[1] == 0xFF)
    {
        for (size_t i = 2; i + 1 < size; i += 2)
        {
            uint32_t unit = ((uint32_t)data[i] << 8) | data[i + 1];
            if (unit >= SURROGATE_HIGH_FIRST && unit < SURROGATE_LOW_FIRST && i + 3 < size)
            {
                uint32_t low = ((uint32_t)data[i + 2] << 8) | data[i + 3];
                if (low >= SURROGATE_LOW_FIRST && low <= SURROGATE_LAST)
                {
                    unit = FIRST_SUPPLEMENTARY + ((unit - SURROGATE_HIGH_FIRST) << 10) +
                           (low - SURROGATE_LOW_FIRST);
                    i += 2;
                }
            }
            utf8_append(unit, out);
        }
        return out;
    }

    if (size >= 3 && data[0] == 0xEF && data[1] == 0xBB && data[2] == 0xBF)
    {
        return bytes.substr(3);
    }

    // PDFDocEncoding matches Latin-1 for the bytes that matter here; 0x80-0x9F are close to
    // WinAnsi's punctuation.
    for (size_t i = 0; i < size; i++)
    {
        uint8_t byte = data[i];
        uint32_t character = byte;
        if (byte >= 0x80 && byte < 0xA0)
        {
            character = encoding_win_ansi(byte);
        }
        if (character != 0)
        {
            utf8_append(character, out);
        }
    }
    return out;
}

std::string pdf_text_from_utf8(const std::string& utf8)
{
    std::vector<uint32_t> characters;
    utf8_decode(utf8, characters);
    bool ascii = true;
    for (uint32_t character : characters)
    {
        ascii = ascii && character >= 0x20 && character < 0x7F;
    }
    if (ascii)
    {
        return utf8;
    }

    std::string bytes = "\xFE\xFF";
    for (uint32_t character : characters)
    {
        if (character >= FIRST_SUPPLEMENTARY)
        {
            uint32_t value = character - FIRST_SUPPLEMENTARY;
            uint32_t high = SURROGATE_HIGH_FIRST + (value >> 10);
            uint32_t low = SURROGATE_LOW_FIRST + (value & 0x3FF);
            bytes += (char)(high >> 8);
            bytes += (char)(high & 0xFF);
            bytes += (char)(low >> 8);
            bytes += (char)(low & 0xFF);
            continue;
        }
        bytes += (char)(character >> 8);
        bytes += (char)(character & 0xFF);
    }
    return bytes;
}
