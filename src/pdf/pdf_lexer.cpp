#include "pdf/pdf_lexer.hpp"

#include <cmath>

constexpr int64_t INTEGER_LIMIT = 1000000000000000000LL;

static void lex_number(PdfLexer& lexer, PdfToken& token);
static void lex_literal_string(PdfLexer& lexer, PdfToken& token);
static void lex_hex_string(PdfLexer& lexer, PdfToken& token);
static void lex_name(PdfLexer& lexer, PdfToken& token);
static void lex_keyword(PdfLexer& lexer, PdfToken& token);
static int hex_value(uint8_t c);
static bool is_regular(uint8_t c);

void pdf_lexer_init(PdfLexer& lexer, const uint8_t* data, size_t len, size_t position)
{
    lexer.data = data;
    lexer.len = len;
    lexer.position = position;
}

bool pdf_lexer_next(PdfLexer& lexer, PdfToken& token)
{
    token.type = PdfTokenType::END;
    token.integer = 0;
    token.real = 0.0;
    token.text.clear();

    pdf_lexer_skip_space(lexer);
    token.offset = lexer.position;
    if (lexer.position >= lexer.len)
    {
        return false;
    }

    uint8_t c = lexer.data[lexer.position];
    switch (c)
    {
        case '(':
            lex_literal_string(lexer, token);
            return true;

        case '<':
            if (lexer.position + 1 < lexer.len && lexer.data[lexer.position + 1] == '<')
            {
                lexer.position += 2;
                token.type = PdfTokenType::DICTIONARY_BEGIN;
                return true;
            }
            lex_hex_string(lexer, token);
            return true;

        case '>':
            lexer.position++;
            if (lexer.position < lexer.len && lexer.data[lexer.position] == '>')
            {
                lexer.position++;
            }
            // A lone '>' is malformed; treat it as '>>' so parsing can continue.
            token.type = PdfTokenType::DICTIONARY_END;
            return true;

        case '[':
            lexer.position++;
            token.type = PdfTokenType::ARRAY_BEGIN;
            return true;

        case ']':
            lexer.position++;
            token.type = PdfTokenType::ARRAY_END;
            return true;

        case '{':
            lexer.position++;
            token.type = PdfTokenType::PROC_BEGIN;
            return true;

        case '}':
            lexer.position++;
            token.type = PdfTokenType::PROC_END;
            return true;

        case ')':
            // Stray ')': skip it as a one-character keyword so the caller sees it.
            lexer.position++;
            token.type = PdfTokenType::KEYWORD;
            token.text = ")";
            return true;

        case '/':
            lex_name(lexer, token);
            return true;
    }

    if ((c >= '0' && c <= '9') || c == '+' || c == '-' || c == '.')
    {
        lex_number(lexer, token);
        return true;
    }

    lex_keyword(lexer, token);
    return true;
}

void pdf_lexer_skip_space(PdfLexer& lexer)
{
    while (lexer.position < lexer.len)
    {
        uint8_t c = lexer.data[lexer.position];
        if (pdf_is_whitespace(c))
        {
            lexer.position++;
            continue;
        }

        if (c != '%')
        {
            return;
        }

        // Comment: runs to the end of the line.
        while (lexer.position < lexer.len && lexer.data[lexer.position] != '\r' &&
               lexer.data[lexer.position] != '\n')
        {
            lexer.position++;
        }
    }
}

bool pdf_token_is_keyword(const PdfToken& token, const char* word)
{
    return token.type == PdfTokenType::KEYWORD && token.text == word;
}

bool pdf_is_whitespace(uint8_t c)
{
    return c == 0 || c == '\t' || c == '\n' || c == '\f' || c == '\r' || c == ' ';
}

bool pdf_is_delimiter(uint8_t c)
{
    return c == '(' || c == ')' || c == '<' || c == '>' || c == '[' || c == ']' || c == '{' ||
           c == '}' || c == '/' || c == '%';
}

// §7.3.3: integers like "123", "-17", reals like "34.5", "-.002", "+4.". No exponents.
static void lex_number(PdfLexer& lexer, PdfToken& token)
{
    bool negative = false;
    bool seen_dot = false;
    bool overflow = false;
    int64_t whole = 0;
    int dropped_digits = 0; // integer digits past INTEGER_LIMIT: the value is whole * 10^this
    double fraction = 0.0;
    double scale = 0.1;

    // Some writers emit doubled signs ("--5"); take the last one.
    while (lexer.position < lexer.len &&
           (lexer.data[lexer.position] == '+' || lexer.data[lexer.position] == '-'))
    {
        negative = lexer.data[lexer.position] == '-';
        lexer.position++;
    }

    while (lexer.position < lexer.len)
    {
        uint8_t c = lexer.data[lexer.position];
        if (c >= '0' && c <= '9')
        {
            if (seen_dot)
            {
                fraction += (c - '0') * scale;
                scale *= 0.1;
            }
            else if (whole < INTEGER_LIMIT / 10)
            {
                whole = whole * 10 + (c - '0');
            }
            else
            {
                // Too big for an integer (checked before multiplying, so it can't wrap): it
                // becomes a real of about the right size.
                overflow = true;
                dropped_digits++;
            }
            lexer.position++;
            continue;
        }

        if (c == '.' && !seen_dot)
        {
            seen_dot = true;
            lexer.position++;
            continue;
        }

        break;
    }

    // Junk glued to a number ("12.3.4", "5abc") is swallowed so the lexer moves on.
    while (lexer.position < lexer.len && is_regular(lexer.data[lexer.position]))
    {
        lexer.position++;
    }

    if (seen_dot || overflow)
    {
        token.type = PdfTokenType::REAL;
        token.real = (double)whole * std::pow(10.0, dropped_digits) + fraction;
        if (negative)
        {
            token.real = -token.real;
        }
        return;
    }

    token.type = PdfTokenType::INTEGER;
    token.integer = negative ? -whole : whole;
}

// §7.3.4.2: balanced parentheses, backslash escapes, end-of-line normalised to \n.
static void lex_literal_string(PdfLexer& lexer, PdfToken& token)
{
    token.type = PdfTokenType::STRING;
    lexer.position++;
    int depth = 1;

    while (lexer.position < lexer.len)
    {
        uint8_t c = lexer.data[lexer.position++];
        if (c == '(')
        {
            depth++;
            token.text.push_back((char)c);
            continue;
        }

        if (c == ')')
        {
            depth--;
            if (depth == 0)
            {
                return;
            }
            token.text.push_back((char)c);
            continue;
        }

        if (c == '\r')
        {
            if (lexer.position < lexer.len && lexer.data[lexer.position] == '\n')
            {
                lexer.position++;
            }
            token.text.push_back('\n');
            continue;
        }

        if (c != '\\')
        {
            token.text.push_back((char)c);
            continue;
        }

        if (lexer.position >= lexer.len)
        {
            return;
        }

        uint8_t e = lexer.data[lexer.position++];
        switch (e)
        {
            case 'n':
                token.text.push_back('\n');
                break;
            case 'r':
                token.text.push_back('\r');
                break;
            case 't':
                token.text.push_back('\t');
                break;
            case 'b':
                token.text.push_back('\b');
                break;
            case 'f':
                token.text.push_back('\f');
                break;
            case '\r':
                // Backslash-newline: line continuation, nothing added.
                if (lexer.position < lexer.len && lexer.data[lexer.position] == '\n')
                {
                    lexer.position++;
                }
                break;
            case '\n':
                break;
            default:
                if (e >= '0' && e <= '7')
                {
                    int value = e - '0';
                    for (int i = 0; i < 2 && lexer.position < lexer.len; i++)
                    {
                        uint8_t d = lexer.data[lexer.position];
                        if (d < '0' || d > '7')
                        {
                            break;
                        }
                        value = value * 8 + (d - '0');
                        lexer.position++;
                    }
                    token.text.push_back((char)(value & 0xFF));
                }
                else
                {
                    // \( \) \\ and unknown escapes: the character itself.
                    token.text.push_back((char)e);
                }
                break;
        }
    }
}

// §7.3.4.3: hex digits, whitespace ignored, odd count padded with 0.
static void lex_hex_string(PdfLexer& lexer, PdfToken& token)
{
    token.type = PdfTokenType::STRING;
    lexer.position++;
    int high = -1;

    while (lexer.position < lexer.len)
    {
        uint8_t c = lexer.data[lexer.position++];
        if (c == '>')
        {
            break;
        }

        int value = hex_value(c);
        if (value < 0)
        {
            continue;
        }

        if (high < 0)
        {
            high = value;
        }
        else
        {
            token.text.push_back((char)(high * 16 + value));
            high = -1;
        }
    }

    if (high >= 0)
    {
        token.text.push_back((char)(high * 16));
    }
}

// §7.3.5: slash, then regular characters; #xx is a hex-encoded byte.
static void lex_name(PdfLexer& lexer, PdfToken& token)
{
    token.type = PdfTokenType::NAME;
    lexer.position++;

    while (lexer.position < lexer.len && is_regular(lexer.data[lexer.position]))
    {
        uint8_t c = lexer.data[lexer.position++];
        if (c == '#' && lexer.position + 1 < lexer.len)
        {
            int high = hex_value(lexer.data[lexer.position]);
            int low = hex_value(lexer.data[lexer.position + 1]);
            if (high >= 0 && low >= 0)
            {
                token.text.push_back((char)(high * 16 + low));
                lexer.position += 2;
                continue;
            }
        }
        token.text.push_back((char)c);
    }
}

static void lex_keyword(PdfLexer& lexer, PdfToken& token)
{
    token.type = PdfTokenType::KEYWORD;
    size_t start = lexer.position;
    while (lexer.position < lexer.len && is_regular(lexer.data[lexer.position]))
    {
        lexer.position++;
    }

    if (lexer.position == start)
    {
        // Can't happen for valid bytes, but always make progress.
        lexer.position++;
    }

    token.text.assign((const char*)lexer.data + start, lexer.position - start);
}

static int hex_value(uint8_t c)
{
    if (c >= '0' && c <= '9')
    {
        return c - '0';
    }
    if (c >= 'a' && c <= 'f')
    {
        return c - 'a' + 10;
    }
    if (c >= 'A' && c <= 'F')
    {
        return c - 'A' + 10;
    }
    return -1;
}

static bool is_regular(uint8_t c)
{
    return !pdf_is_whitespace(c) && !pdf_is_delimiter(c);
}
