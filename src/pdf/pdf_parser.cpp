#include "pdf/pdf_parser.hpp"

// Deeper nesting than this is treated as malformed, so bad files can't overflow the stack.
constexpr int MAX_DEPTH = 200;
constexpr int64_t MAX_OBJECT_NUMBER = 10000000;

static bool parse_value(PdfLexer& lexer, const PdfToken& first, PdfObject& out, int depth);
static void parse_array(PdfLexer& lexer, PdfObject& out, int depth);
static void parse_dictionary(PdfLexer& lexer, PdfObject& out, int depth);
static bool try_reference(PdfLexer& lexer, const PdfToken& first, PdfObject& out);

bool pdf_parse_object(PdfLexer& lexer, PdfObject& out)
{
    out = PdfObject{};
    PdfToken token;
    if (!pdf_lexer_next(lexer, token))
    {
        return false;
    }

    return parse_value(lexer, token, out, 0);
}

bool pdf_parse_indirect(PdfLexer& lexer, int& number, int& generation, PdfObject& out,
                        size_t& stream_start)
{
    out = PdfObject{};
    stream_start = 0;
    if (!pdf_parse_indirect_header(lexer, number, generation))
    {
        return false;
    }

    PdfToken token;
    if (!pdf_lexer_next(lexer, token))
    {
        return false;
    }

    // "n g obj endobj" is a valid (if odd) way to write null.
    if (pdf_token_is_keyword(token, "endobj"))
    {
        return true;
    }

    if (!parse_value(lexer, token, out, 0))
    {
        return false;
    }

    if (out.type != PdfType::DICTIONARY)
    {
        return true;
    }

    size_t after_dictionary = lexer.position;
    if (!pdf_lexer_next(lexer, token) || !pdf_token_is_keyword(token, "stream"))
    {
        lexer.position = after_dictionary;
        return true;
    }

    // §7.3.8.1: "stream" is followed by CRLF or LF. Accept a lone CR too.
    size_t position = lexer.position;
    if (position < lexer.len && lexer.data[position] == '\r')
    {
        position++;
    }
    if (position < lexer.len && lexer.data[position] == '\n')
    {
        position++;
    }

    out.type = PdfType::STREAM;
    stream_start = position;
    lexer.position = position;
    return true;
}

bool pdf_parse_indirect_header(PdfLexer& lexer, int& number, int& generation)
{
    PdfToken number_token;
    PdfToken generation_token;
    PdfToken object_token;
    if (!pdf_lexer_next(lexer, number_token) || number_token.type != PdfTokenType::INTEGER)
    {
        return false;
    }
    if (!pdf_lexer_next(lexer, generation_token) || generation_token.type != PdfTokenType::INTEGER)
    {
        return false;
    }
    if (!pdf_lexer_next(lexer, object_token) || !pdf_token_is_keyword(object_token, "obj"))
    {
        return false;
    }

    if (number_token.integer < 0 || number_token.integer > MAX_OBJECT_NUMBER ||
        generation_token.integer < 0 || generation_token.integer > 65535)
    {
        return false;
    }

    number = (int)number_token.integer;
    generation = (int)generation_token.integer;
    return true;
}

static bool parse_value(PdfLexer& lexer, const PdfToken& first, PdfObject& out, int depth)
{
    if (depth > MAX_DEPTH)
    {
        return false;
    }

    switch (first.type)
    {
        case PdfTokenType::INTEGER:
            if (try_reference(lexer, first, out))
            {
                return true;
            }
            out = pdf_make_int(first.integer);
            return true;

        case PdfTokenType::REAL:
            out = pdf_make_real(first.real);
            return true;

        case PdfTokenType::STRING:
            out = pdf_make_string(first.text);
            return true;

        case PdfTokenType::NAME:
            out = pdf_make_name(first.text);
            return true;

        case PdfTokenType::ARRAY_BEGIN:
            parse_array(lexer, out, depth + 1);
            return true;

        case PdfTokenType::DICTIONARY_BEGIN:
            parse_dictionary(lexer, out, depth + 1);
            return true;

        case PdfTokenType::KEYWORD:
            if (first.text == "true" || first.text == "false")
            {
                out = pdf_make_bool(first.text == "true");
                return true;
            }
            if (first.text == "null")
            {
                out = pdf_make_null();
                return true;
            }
            return false;

        case PdfTokenType::END:
        case PdfTokenType::ARRAY_END:
        case PdfTokenType::DICTIONARY_END:
        case PdfTokenType::PROC_BEGIN:
        case PdfTokenType::PROC_END:
            return false;
    }

    return false;
}

static void parse_array(PdfLexer& lexer, PdfObject& out, int depth)
{
    out = pdf_make_array();
    PdfToken token;
    while (pdf_lexer_next(lexer, token))
    {
        if (token.type == PdfTokenType::ARRAY_END)
        {
            return;
        }

        PdfObject item;
        if (parse_value(lexer, token, item, depth))
        {
            out.items.push_back(item);
            continue;
        }

        // A token that can't be a value ends the array early (e.g. "endobj" after a missing
        // "]"). Put it back for the caller.
        if (token.type == PdfTokenType::KEYWORD || token.type == PdfTokenType::DICTIONARY_END)
        {
            lexer.position = token.offset;
            return;
        }
    }
}

static void parse_dictionary(PdfLexer& lexer, PdfObject& out, int depth)
{
    out = pdf_make_dictionary();
    PdfToken token;
    while (pdf_lexer_next(lexer, token))
    {
        if (token.type == PdfTokenType::DICTIONARY_END)
        {
            return;
        }

        if (token.type != PdfTokenType::NAME)
        {
            // Not a key: malformed. Stop at structure keywords, skip anything else.
            if (token.type == PdfTokenType::KEYWORD)
            {
                lexer.position = token.offset;
                return;
            }
            continue;
        }

        std::string key = token.text;
        PdfToken value_token;
        if (!pdf_lexer_next(lexer, value_token))
        {
            return;
        }

        if (value_token.type == PdfTokenType::DICTIONARY_END)
        {
            // "/Key >>": key without a value counts as null.
            out.keys.push_back(key);
            out.items.push_back(pdf_make_null());
            return;
        }

        PdfObject value;
        if (!parse_value(lexer, value_token, value, depth))
        {
            if (value_token.type == PdfTokenType::KEYWORD)
            {
                lexer.position = value_token.offset;
                return;
            }
            continue;
        }

        out.keys.push_back(key);
        out.items.push_back(value);
    }
}

// After an integer, "g R" makes it a reference. Otherwise the lexer is left untouched.
static bool try_reference(PdfLexer& lexer, const PdfToken& first, PdfObject& out)
{
    size_t saved = lexer.position;
    PdfToken generation_token;
    PdfToken r_token;
    if (pdf_lexer_next(lexer, generation_token) &&
        generation_token.type == PdfTokenType::INTEGER && pdf_lexer_next(lexer, r_token) &&
        pdf_token_is_keyword(r_token, "R") && first.integer >= 0 &&
        first.integer <= MAX_OBJECT_NUMBER && generation_token.integer >= 0 &&
        generation_token.integer <= 65535)
    {
        out = pdf_make_reference((int)first.integer, (int)generation_token.integer);
        return true;
    }

    lexer.position = saved;
    return false;
}
