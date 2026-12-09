#pragma once

#include "font/font_truetype.hpp"
#include "pdf/pdf_document.hpp"
#include "render/path.hpp"

#include <array>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

// PDF fonts, ISO 32000-1 §9.6–9.7: from a font dictionary to glyph outlines and widths.
// Embedded TrueType fonts are used as they are. Fonts that aren't embedded, or that use a
// format we don't read yet, are drawn with the closest Windows font (Helvetica -> Arial).

struct PdfFont
{
    std::string name;
    bool usable = false;   // has outlines we can draw
    bool two_byte = false; // composite font with 2-byte codes
    TrueTypeFont truetype;

    // Simple fonts: per code. Widths are in text space units (1/1000 of the font size).
    std::array<double, 256> widths = {};
    std::array<bool, 256> has_width = {};
    std::array<int, 256> glyphs = {};
    double missing_width = 0.0;

    // Composite fonts: widths per CID, and the CID to glyph map (empty means identity).
    std::unordered_map<uint32_t, double> cid_widths;
    double default_width = 1.0;
    std::vector<uint16_t> cid_to_glyph;
    // Composite fonts drawn with a substitute: code to the substitute's glyph, through the
    // font's /ToUnicode map (the substitute's glyph numbers aren't the font's CIDs).
    std::unordered_map<uint32_t, int> code_glyphs;

    std::unordered_map<int, Path> glyph_cache;
};

// Windows font files already read, by file name, shared between fonts.
struct FontFiles
{
    std::unordered_map<std::string, std::vector<uint8_t>> files;
};

// Loads the font. Always fills widths so text advances correctly; font.usable says whether
// glyphs can be drawn.
void pdf_font_load(PdfDocument& document, const PdfObject& dictionary, FontFiles& files,
                   PdfFont& font);

// Loads the Windows font that stands in for a standard font name (e.g. "Helvetica" -> Arial)
// as a simple WinAnsi font. Returns false if it can't be read.
bool pdf_font_load_system(const std::string& base_font, FontFiles& files, PdfFont& font);

// Reads the next character code from a string shown with this font. Returns the number of
// bytes used (1 or 2), or 0 at the end.
size_t pdf_font_next_code(const PdfFont& font, const std::string& text, size_t position,
                          uint32_t& code);

// Horizontal advance of a code in text space units.
double pdf_font_advance(const PdfFont& font, uint32_t code);

// The glyph outline for a code in text space units (y up), or nullptr if there is none.
const Path* pdf_font_glyph(PdfFont& font, uint32_t code);
