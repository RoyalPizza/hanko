#pragma once

#include "pdf/pdf_lexer.hpp"
#include "pdf/pdf_object.hpp"

#include <cstddef>

// Builds objects from tokens, ISO 32000-1 §7.3.

// Parses one direct object at the lexer position, recognising "n g R" references. Returns
// false if there is no object there (end of data, or a token that can't start an object).
bool pdf_parse_object(PdfLexer& lexer, PdfObject& out);

// Parses "n g obj <object>" at the lexer position (§7.3.10). If the object is a stream
// dictionary followed by "stream", out becomes a STREAM with its dictionary, no data yet, and
// stream_start is the offset of the first data byte. Otherwise stream_start is 0.
bool pdf_parse_indirect(PdfLexer& lexer, int& number, int& generation, PdfObject& out,
                        size_t& stream_start);

// Parses just "n g obj" at the lexer position. Used to check xref offsets.
bool pdf_parse_indirect_header(PdfLexer& lexer, int& number, int& generation);
