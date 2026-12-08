#include "pdf/pdf_serialize.hpp"

#include "pdf/pdf_lexer.hpp"

#include <cmath>
#include <cstdio>

constexpr size_t NO_LIMIT = (size_t)-1;
constexpr int SIGNIFICANT_DIGITS = 15;
constexpr int MAX_DECIMALS = 20;
constexpr double MAX_REAL = 1e38; // a 32-bit float's range, which PDF readers expect

static void serialize(const PdfObject& object, size_t max_items, std::string& out);
static void serialize_real(double value, std::string& out);
static void serialize_string(const std::string& bytes, std::string& out);
static void serialize_name(const std::string& name, std::string& out);

void pdf_serialize(const PdfObject& object, std::string& out)
{
    serialize(object, NO_LIMIT, out);
}

void pdf_serialize_short(const PdfObject& object, size_t max_items, std::string& out)
{
    serialize(object, max_items, out);
}

static void serialize(const PdfObject& object, size_t max_items, std::string& out)
{
    char buffer[64];
    switch (object.type)
    {
        case PdfType::NULL_VALUE:
            out += "null";
            return;

        case PdfType::BOOL:
            out += object.boolean ? "true" : "false";
            return;

        case PdfType::INT:
            snprintf(buffer, sizeof(buffer), "%lld", (long long)object.integer);
            out += buffer;
            return;

        case PdfType::REAL:
            serialize_real(object.real, out);
            return;

        case PdfType::STRING:
            serialize_string(object.text, out);
            return;

        case PdfType::NAME:
            serialize_name(object.text, out);
            return;

        case PdfType::REFERENCE:
            snprintf(buffer, sizeof(buffer), "%d %d R", object.reference_number,
                     object.reference_generation);
            out += buffer;
            return;

        case PdfType::ARRAY:
            out += "[";
            for (size_t i = 0; i < object.items.size(); i++)
            {
                if (i == max_items)
                {
                    snprintf(buffer, sizeof(buffer), " ...%zu more", object.items.size() - i);
                    out += buffer;
                    break;
                }
                if (i > 0)
                {
                    out += " ";
                }
                serialize(object.items[i], max_items, out);
            }
            out += "]";
            return;

        case PdfType::DICTIONARY:
        case PdfType::STREAM:
            out += "<<";
            for (size_t i = 0; i < object.keys.size(); i++)
            {
                if (i == max_items)
                {
                    snprintf(buffer, sizeof(buffer), " ...%zu more", object.keys.size() - i);
                    out += buffer;
                    break;
                }
                serialize_name(object.keys[i], out);
                // Values that start with a delimiter can follow the key directly.
                PdfType value_type = object.items[i].type;
                if (value_type != PdfType::NAME && value_type != PdfType::ARRAY &&
                    value_type != PdfType::DICTIONARY && value_type != PdfType::STRING)
                {
                    out += " ";
                }
                serialize(object.items[i], max_items, out);
            }
            out += ">>";
            return;
    }
}

// Fixed-point (PDF has no exponents) with enough digits to keep the value: 15 significant
// digits, trailing zeros dropped. Values too large for fixed-point are clamped to PDF's real
// range, which keeps the text short.
static void serialize_real(double value, std::string& out)
{
    if (!std::isfinite(value))
    {
        out += "0";
        return;
    }
    if (value > MAX_REAL)
    {
        value = MAX_REAL;
    }
    if (value < -MAX_REAL)
    {
        value = -MAX_REAL;
    }

    int whole_digits = value == 0.0 ? 1 : (int)std::floor(std::log10(std::fabs(value))) + 1;
    int decimals = SIGNIFICANT_DIGITS - whole_digits;
    if (decimals < 0)
    {
        decimals = 0;
    }
    if (decimals > MAX_DECIMALS)
    {
        decimals = MAX_DECIMALS;
    }

    char buffer[128];
    snprintf(buffer, sizeof(buffer), "%.*f", decimals, value);
    std::string text = buffer;
    if (text.find('.') != std::string::npos)
    {
        while (text.back() == '0')
        {
            text.pop_back();
        }
        if (text.back() == '.')
        {
            text.pop_back();
        }
    }
    if (text == "-0")
    {
        text = "0";
    }
    out += text;
}

// Literal string when the bytes are plain text, hex string otherwise.
static void serialize_string(const std::string& bytes, std::string& out)
{
    bool is_text = true;
    for (char c : bytes)
    {
        uint8_t byte = (uint8_t)c;
        if ((byte < 0x20 && byte != '\n' && byte != '\r' && byte != '\t') || byte > 0x7E)
        {
            is_text = false;
            break;
        }
    }

    if (!is_text)
    {
        const char* digits = "0123456789ABCDEF";
        out += "<";
        for (char c : bytes)
        {
            uint8_t byte = (uint8_t)c;
            out += digits[byte >> 4];
            out += digits[byte & 0x0F];
        }
        out += ">";
        return;
    }

    out += "(";
    for (char c : bytes)
    {
        switch (c)
        {
            case '(':
                out += "\\(";
                break;
            case ')':
                out += "\\)";
                break;
            case '\\':
                out += "\\\\";
                break;
            case '\n':
                out += "\\n";
                break;
            case '\r':
                out += "\\r";
                break;
            case '\t':
                out += "\\t";
                break;
            default:
                out += c;
                break;
        }
    }
    out += ")";
}

// §7.3.5: bytes outside the printable range, delimiters and '#' are written as #xx.
static void serialize_name(const std::string& name, std::string& out)
{
    const char* digits = "0123456789ABCDEF";
    out += "/";
    for (char c : name)
    {
        uint8_t byte = (uint8_t)c;
        if (byte < 0x21 || byte > 0x7E || byte == '#' || pdf_is_delimiter(byte))
        {
            out += "#";
            out += digits[byte >> 4];
            out += digits[byte & 0x0F];
        }
        else
        {
            out += c;
        }
    }
}
