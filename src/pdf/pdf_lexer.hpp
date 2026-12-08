#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

// Splits PDF bytes into tokens, ISO 32000-1 §7.2. Used for file structure and content streams.

enum class PdfTokenType
{
    END,
    INTEGER,
    REAL,
    STRING,  // literal or hex string, decoded to bytes
    NAME,    // without the slash, #xx escapes decoded
    KEYWORD, // true, false, null, obj, R, stream, operators, ...
    ARRAY_BEGIN,
    ARRAY_END,
    DICTIONARY_BEGIN,
    DICTIONARY_END,
    PROC_BEGIN, // { in PostScript calculator functions
    PROC_END,
};

struct PdfToken
{
    PdfTokenType type = PdfTokenType::END;
    int64_t integer = 0;
    double real = 0.0;
    std::string text;  // STRING, NAME, KEYWORD
    size_t offset = 0; // where the token starts
};

struct PdfLexer
{
    const uint8_t* data = nullptr;
    size_t len = 0;
    size_t position = 0;
};

void pdf_lexer_init(PdfLexer& lexer, const uint8_t* data, size_t len, size_t position);

// Reads the next token. Returns false at the end of the data (token type END). Malformed input
// never fails: the lexer always makes progress and returns its best reading.
bool pdf_lexer_next(PdfLexer& lexer, PdfToken& token);

// Skips whitespace and comments.
void pdf_lexer_skip_space(PdfLexer& lexer);

// True if the token is the keyword word.
bool pdf_token_is_keyword(const PdfToken& token, const char* word);

bool pdf_is_whitespace(uint8_t c);
bool pdf_is_delimiter(uint8_t c);
