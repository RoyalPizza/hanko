#pragma once

#include <cstdint>
#include <string>

// Character encodings for simple fonts, ISO 32000-1 §9.6.6 and Annex D.

// Unicode for a WinAnsiEncoding code, 0 if the code has no character.
uint32_t encoding_win_ansi(uint8_t code);

// The WinAnsiEncoding code for a Unicode character. Returns false if WinAnsi doesn't have it.
bool encoding_unicode_to_win_ansi(uint32_t unicode, uint8_t& code);

// Unicode for a glyph name ("A", "eacute", "uni20AC", ...), 0 if unknown.
uint32_t encoding_glyph_name_to_unicode(const std::string& name);
