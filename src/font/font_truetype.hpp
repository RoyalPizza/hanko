#pragma once

#include "render/path.hpp"

#include <cstdint>
#include <vector>

// TrueType font files (the "glyf" outline flavour of OpenType): character maps, glyph outlines
// and advance widths. Apple/Microsoft TrueType reference, OpenType spec tables cmap, glyf,
// loca, head, hhea, hmtx, maxp.

struct TrueTypeFont
{
    std::vector<uint8_t> data;
    uint32_t glyf_offset = 0;
    uint32_t glyf_len = 0;
    uint32_t loca_offset = 0;
    uint32_t loca_len = 0;
    uint32_t hmtx_offset = 0;
    uint32_t hmtx_len = 0;
    int units_per_em = 1000;
    bool long_loca = false;
    int glyph_count = 0;
    int metric_count = 0; // hhea numberOfHMetrics

    // Character map subtables (offsets into data, 0 if the font has none).
    uint32_t cmap_unicode = 0;   // platform 3 encoding 1 or 10, or platform 0
    uint32_t cmap_symbol = 0;    // platform 3 encoding 0
    uint32_t cmap_mac_roman = 0; // platform 1 encoding 0
};

// Parses the font's table directory. data is copied. Returns false if it isn't a usable
// TrueType font (e.g. a CFF-flavoured OpenType font).
bool truetype_load(const std::vector<uint8_t>& data, TrueTypeFont& font);

// Glyph index for code in one cmap subtable (formats 0, 4, 6, 12). 0 means no glyph.
int truetype_lookup(const TrueTypeFont& font, uint32_t subtable, uint32_t code);

// The glyph's outline in em units (font units divided by units per em), y up. Composite
// glyphs are expanded. Returns false for a broken glyph; empty glyphs (space) give an empty
// path and true.
bool truetype_glyph_path(const TrueTypeFont& font, int glyph, Path& out);

// Advance width in em units, from hmtx.
double truetype_advance(const TrueTypeFont& font, int glyph);
