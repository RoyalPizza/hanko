#pragma once

#include "font/pdf_font.hpp"
#include "pdf/pdf_document.hpp"
#include "render/geometry.hpp"
#include "render/raster.hpp"
#include "settings.hpp"
#include "stamp/stamp_template.hpp"

#include <ctime>
#include <string>
#include <vector>

// Markups we place: text (FreeText) and pen strokes (Ink), written as standard annotations
// with appearance streams (ISO 32000-1 §12.5.6.6, §12.5.6.13), so any viewer shows them.
//
// Positions are in "display points": points on the page as it is shown, origin at the top-left
// corner, y down, after /Rotate. Writing converts them to the page's own coordinates, so a
// markup reads upright on a rotated page too.

enum class MarkupKind
{
    TEXT,
    INK,
};

struct Markup
{
    MarkupKind kind = MarkupKind::TEXT;
    size_t page_index = 0;
    std::string subject; // the template name
    std::string author;
    time_t created = 0;  // when it was placed
    time_t modified = 0; // when it was last moved (same as created if never)
    std::string text;    // TEXT, UTF-8
    double font_size = 10.0;
    Color color;
    double line_width = 1.5; // INK
    double x = 0.0;          // box, in display points
    double y = 0.0;
    double width = 0.0;
    double height = 0.0;
    std::vector<std::vector<Point>> strokes; // INK: display points relative to (x, y)
};

// A change to a markup that was already in the file: moved by (move_x, move_y) display points,
// or deleted. Only markups stored as their own object (number > 0) can be changed.
struct MarkupChange
{
    int number = 0;
    int generation = 0;
    size_t page_index = 0;
    bool deleted = false;
    double move_x = 0.0;
    double move_y = 0.0;
};

// The font text markups are measured and drawn with: Helvetica (Arial on Windows).
bool markup_load_font(FontFiles& files, PdfFont& font);

// A new markup from a template, centred on the display point (x, y) of a page. text is used
// for templates that ask for it; others fill in their own text.
void markup_from_template(const StampTemplate& stamp, const std::string& text,
                          const Settings& settings, time_t when, size_t page_index, double x,
                          double y, const PdfFont& font, Markup& markup);

// Writes new markups and changes to existing ones as one incremental update (the whole new
// file in out). A moved markup gets /M set to changed_at. Logs and returns false if it can't,
// e.g. a page's /Annots can't be read.
bool markup_write(PdfDocument& document, const std::vector<Markup>& markups,
                  const std::vector<MarkupChange>& changes, time_t changed_at,
                  std::vector<uint8_t>& out);
