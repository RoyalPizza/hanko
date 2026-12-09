#pragma once

#include "font/pdf_font.hpp"
#include "pdf/pdf_document.hpp"
#include "render/bitmap.hpp"
#include "render/geometry.hpp"
#include "render/raster.hpp"

#include <ctime>
#include <string>
#include <vector>

// Markups we place: text (FreeText), pen strokes (Ink), straight lines (Line) and snapshots
// (Stamp), written as standard annotations with appearance streams (ISO 32000-1 §12.5.6.6,
// §12.5.6.7, §12.5.6.12, §12.5.6.13), so any viewer shows them.
//
// Positions are in "display points": points on the page as it is shown, origin at the top-left
// corner, y down, after /Rotate. Writing converts them to the page's own coordinates, so a
// markup reads upright on a rotated page too.

enum class MarkupKind
{
    TEXT,
    INK,
    LINE,
    SNAPSHOT, // part of a page copied as vector content (stamp/snapshot.hpp)
};

struct Markup
{
    MarkupKind kind = MarkupKind::TEXT;
    size_t page_index = 0;
    std::string subject; // e.g. the stamp's name, or "Text"
    std::string author;
    time_t created = 0;  // when it was placed
    time_t modified = 0; // when it was last changed (same as created if never)
    std::string text;    // TEXT, UTF-8
    double font_size = 10.0;
    Color color;
    double line_width = 1.5; // INK and LINE
    double x = 0.0;          // box, in display points
    double y = 0.0;
    double width = 0.0;
    double height = 0.0;
    // INK: one or more strokes; LINE: one stroke of two points. Display points relative to
    // (x, y).
    std::vector<std::vector<Point>> strokes;
    // SNAPSHOT: the snapshot PDF, stretched to the box; and its file in the snapshots folder
    // once its stamp is saved (empty before).
    std::vector<uint8_t> snapshot;
    std::string snapshot_file;
};

// A change to a markup that was already in the file, or its deletion. Only markups stored as
// their own object (number > 0) can be changed. In display points, a point p of the markup
// goes to (p - box) * scale + box + move: scaled about the corner (box_x, box_y), then moved.
struct MarkupChange
{
    int number = 0;
    int generation = 0;
    size_t page_index = 0;
    bool deleted = false;
    double move_x = 0.0;
    double move_y = 0.0;
    double box_x = 0.0;
    double box_y = 0.0;
    double scale_x = 1.0;
    double scale_y = 1.0;
};

// True if the change moves or scales the markup.
bool markup_change_moves(const MarkupChange& change);

// The font text markups are measured and drawn with: Helvetica (Arial on Windows).
bool markup_load_font(FontFiles& files, PdfFont& font);

// Sets a text markup's width and height from its text and font size.
void markup_fit_text(Markup& markup, const PdfFont& font);

// Where a text markup's text sits in its box, in points: from the box's left edge to the first
// letter, and from the box's top to the baseline.
double markup_text_left(const Markup& markup);
double markup_text_baseline(const Markup& markup);

// Sets an ink or line markup's box to the bounds of its strokes (plus half the line width),
// moving the strokes so the box starts at (x, y).
void markup_fit_strokes(Markup& markup);

// Scales a markup about the display point (origin_x, origin_y): text by its font size (scale_y;
// text is only scaled uniformly), ink and lines by their stroke points (the pen width stays),
// a snapshot by its box.
// Its box is fitted again; text needs the font for that.
void markup_scale(Markup& markup, const PdfFont& font, double origin_x, double origin_y,
                  double scale_x, double scale_y);

// Draws the markup as it will look once saved, into a transparent bitmap covering its box at
// pixels_per_point. area is where that bitmap goes, in display pixels (display points times
// pixels_per_point).
void markup_draw(const Markup& markup, PdfFont& font, double pixels_per_point, Bitmap& bitmap,
                 IntRect& area);

// Reads an existing annotation back as a Markup (FreeText, Ink and Line). Returns false for
// other kinds.
bool markup_from_annotation(PdfDocument& document, size_t page_index, const PdfObject& annotation,
                            Markup& markup);

// Writes blank pages inserted in memory (pdf/pdf_pages.hpp), new markups and changes to
// existing ones as one incremental update (the whole new file in out). A moved or scaled markup
// gets /M set to changed_at. Logs and returns false if it can't, e.g. a page's /Annots can't be
// read.
bool markup_write(PdfDocument& document, const std::vector<Markup>& markups,
                  const std::vector<MarkupChange>& changes, time_t changed_at,
                  std::vector<uint8_t>& out);
