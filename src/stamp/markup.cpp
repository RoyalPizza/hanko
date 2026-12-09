#include "stamp/markup.hpp"

#include "font/font_encoding.hpp"
#include "log.hpp"
#include "pdf/pdf_date.hpp"
#include "pdf/pdf_pages.hpp"
#include "pdf/pdf_serialize.hpp"
#include "pdf/pdf_text.hpp"
#include "pdf/pdf_writer.hpp"
#include "render/pdf_render.hpp"
#include "render/stroke.hpp"
#include "stamp/snapshot.hpp"
#include "utf8.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>

constexpr double DISPLAY_DPI = 72.0;         // display points: one unit per point
constexpr double TEXT_PADDING = 0.2;         // of the font size, left and right
constexpr double TEXT_HEIGHT = 1.3;          // of the font size
constexpr double TEXT_BASELINE = 0.3;        // of the font size, above the box bottom
constexpr int64_t ANNOTATION_FLAG_PRINT = 4; // §12.5.3, Table 165
constexpr uint8_t UNKNOWN_CHARACTER = '?';
constexpr double COLOR_PRECISION = 10000.0;
constexpr const char* TEXT_FONT = "Helvetica";
constexpr const char* TEXT_FONT_RESOURCE = "Helv";
constexpr int DRAW_MARGIN = 2;         // pixels around a drawn markup for anti-aliasing
constexpr double DRAW_TOLERANCE = 0.2; // pixels
constexpr int64_t MAX_DRAW_PIXELS = 64LL * 1024 * 1024;
constexpr double MAX_COORDINATE = 1.0e7; // points; far beyond any page (PDF's limit is 14400)

static std::string win_ansi_bytes(const std::string& utf8);
static void read_default_appearance(const std::string& text, Markup& markup);
static void read_default_style(const std::string& text, Markup& markup);
static bool read_number_array(PdfDocument& document, const PdfObject* object, double* values,
                              size_t count);
static double text_width(const PdfFont& font, const std::string& bytes, double size);
static PdfObject number_array(const double* values, size_t count);
static double color_component(double value);
static PdfObject color_array(Color color);
static std::string color_operator(Color color, const char* op);
static std::string number_text(double value);
static void display_box_to_rect(const Markup& markup, const Matrix& to_page, double rect[4]);
static void build_text(const Markup& markup, const PdfPage& page, const Matrix& to_page,
                       PdfUpdate& update, PdfObject& annotation);
static void build_strokes(const Markup& markup, const Matrix& to_page, PdfUpdate& update,
                          PdfObject& annotation);
static bool build_snapshot(const Markup& markup, const PdfPage& page, const Matrix& to_page,
                           PdfUpdate& update, PdfObject& annotation);
static void rotation_matrix(const PdfPage& page, double matrix[6]);
static bool markup_numbers_ok(const Markup& markup);
static bool change_numbers_ok(const MarkupChange& change);
static bool number_ok(double value);
static void draw_snapshot(const Markup& markup, int x, int y, int width, int height,
                          Bitmap& bitmap);
static bool update_page_annotations(PdfDocument& document, const PdfPage& page,
                                    const std::vector<int>& added, const std::vector<int>& removed,
                                    PdfUpdate& update);
static bool write_update(PdfDocument& document, const std::vector<Markup>& markups,
                         const std::vector<MarkupChange>& changes, time_t changed_at,
                         std::vector<uint8_t>& out);
static bool change_existing(PdfDocument& document, const MarkupChange& change,
                            const std::string& changed_date, PdfUpdate& update);
static void transform_pairs(PdfObject& array, const Matrix& m);
static void normalize_rect(PdfObject& rect);
static std::string scale_font_size(const std::string& appearance, double factor);

bool markup_change_moves(const MarkupChange& change)
{
    return change.move_x != 0.0 || change.move_y != 0.0 || change.scale_x != 1.0 ||
           change.scale_y != 1.0;
}

bool markup_load_font(FontFiles& files, PdfFont& font)
{
    return pdf_font_load_system(TEXT_FONT, files, font);
}

void markup_fit_text(Markup& markup, const PdfFont& font)
{
    double size = markup.font_size;
    markup.width = text_width(font, win_ansi_bytes(markup.text), size) + 2.0 * TEXT_PADDING * size;
    markup.height = TEXT_HEIGHT * size;
}

double markup_text_left(const Markup& markup)
{
    return TEXT_PADDING * markup.font_size;
}

double markup_text_baseline(const Markup& markup)
{
    return markup.height - TEXT_BASELINE * markup.font_size;
}

void markup_fit_strokes(Markup& markup)
{
    double min_x = 1e300;
    double min_y = 1e300;
    double max_x = -1e300;
    double max_y = -1e300;
    for (const std::vector<Point>& stroke : markup.strokes)
    {
        for (const Point& p : stroke)
        {
            min_x = std::fmin(min_x, p.x);
            min_y = std::fmin(min_y, p.y);
            max_x = std::fmax(max_x, p.x);
            max_y = std::fmax(max_y, p.y);
        }
    }
    if (min_x > max_x)
    {
        markup.width = 0.0;
        markup.height = 0.0;
        return;
    }

    // The box includes half the pen on every side.
    double half = markup.line_width / 2.0;
    double shift_x = min_x - half;
    double shift_y = min_y - half;
    for (std::vector<Point>& stroke : markup.strokes)
    {
        for (Point& p : stroke)
        {
            p.x -= shift_x;
            p.y -= shift_y;
        }
    }
    markup.x += shift_x;
    markup.y += shift_y;
    markup.width = max_x - min_x + markup.line_width;
    markup.height = max_y - min_y + markup.line_width;
}

void markup_scale(Markup& markup, const PdfFont& font, double origin_x, double origin_y,
                  double scale_x, double scale_y)
{
    if (markup.kind == MarkupKind::SNAPSHOT)
    {
        markup.x = origin_x + (markup.x - origin_x) * scale_x;
        markup.y = origin_y + (markup.y - origin_y) * scale_y;
        markup.width *= scale_x;
        markup.height *= scale_y;
        return;
    }
    if (markup.kind == MarkupKind::TEXT)
    {
        markup.x = origin_x + (markup.x - origin_x) * scale_y;
        markup.y = origin_y + (markup.y - origin_y) * scale_y;
        markup.font_size *= scale_y;
        markup_fit_text(markup, font);
        return;
    }

    // The box scales about the origin. It holds half the pen on each side, which stays, so the
    // points scale inside the box less that margin. Stroke points are relative to the box.
    double half = markup.line_width / 2.0;
    double x0 = origin_x + (markup.x - origin_x) * scale_x;
    double y0 = origin_y + (markup.y - origin_y) * scale_y;
    double inner_width = markup.width - 2.0 * half;
    double inner_height = markup.height - 2.0 * half;
    double inner_x = inner_width > 0.0
                         ? std::fmax(0.0, (markup.width * scale_x - 2.0 * half) / inner_width)
                         : scale_x;
    double inner_y = inner_height > 0.0
                         ? std::fmax(0.0, (markup.height * scale_y - 2.0 * half) / inner_height)
                         : scale_y;
    for (std::vector<Point>& stroke : markup.strokes)
    {
        for (Point& p : stroke)
        {
            p.x = x0 + half + (p.x - half) * inner_x;
            p.y = y0 + half + (p.y - half) * inner_y;
        }
    }
    markup.x = 0.0;
    markup.y = 0.0;
    markup_fit_strokes(markup);
}

void markup_draw(const Markup& markup, PdfFont& font, double pixels_per_point, Bitmap& bitmap,
                 IntRect& area)
{
    double scale = pixels_per_point;
    area = { (int)std::floor(markup.x * scale) - DRAW_MARGIN,
             (int)std::floor(markup.y * scale) - DRAW_MARGIN,
             (int)std::ceil((markup.x + markup.width) * scale) + DRAW_MARGIN,
             (int)std::ceil((markup.y + markup.height) * scale) + DRAW_MARGIN };
    int width = area.x1 - area.x0;
    int height = area.y1 - area.y0;
    if (width <= 0 || height <= 0 || (int64_t)width * height > MAX_DRAW_PIXELS)
    {
        bitmap_create_transparent(bitmap, 0, 0);
        area = IntRect{};
        return;
    }
    bitmap_create_transparent(bitmap, width, height);
    Clip clip;
    clip.rect = { 0, 0, width, height };
    double origin_x = -area.x0;
    double origin_y = -area.y0;

    if (markup.kind == MarkupKind::SNAPSHOT)
    {
        draw_snapshot(markup, DRAW_MARGIN, DRAW_MARGIN, width - 2 * DRAW_MARGIN,
                      height - 2 * DRAW_MARGIN, bitmap);
        return;
    }
    if (markup.kind == MarkupKind::TEXT)
    {
        // The same layout as the appearance stream: padding on the left, baseline above the
        // bottom of the box.
        double size = markup.font_size;
        double pen_x = (markup.x + TEXT_PADDING * size) * scale + origin_x;
        double baseline = (markup.y + markup.height - TEXT_BASELINE * size) * scale + origin_y;
        double glyph_scale = size * scale;
        for (char c : win_ansi_bytes(markup.text))
        {
            uint32_t code = (uint8_t)c;
            const Path* glyph = pdf_font_glyph(font, code);
            if (glyph != nullptr && !glyph->verbs.empty())
            {
                Matrix m = { glyph_scale, 0.0, 0.0, -glyph_scale, pen_x, baseline };
                std::vector<FlatPath> polygons;
                path_flatten(*glyph, m, DRAW_TOLERANCE, polygons);
                raster_fill(bitmap, polygons, FillRule::NONZERO, markup.color, 1.0, clip);
            }
            pen_x += pdf_font_advance(font, code) * glyph_scale;
        }
        return;
    }

    std::vector<FlatPath> lines;
    for (const std::vector<Point>& stroke : markup.strokes)
    {
        FlatPath line;
        for (const Point& p : stroke)
        {
            line.points.push_back(
                { (markup.x + p.x) * scale + origin_x, (markup.y + p.y) * scale + origin_y });
        }
        lines.push_back(line);
    }
    StrokeStyle style;
    style.width = std::fmax(markup.line_width * scale, 1.0);
    style.cap = LineCap::ROUND;
    style.join = LineJoin::ROUND;
    std::vector<FlatPath> polygons;
    stroke_polylines(lines, style, DRAW_TOLERANCE, polygons);
    raster_fill(bitmap, polygons, FillRule::NONZERO, markup.color, 1.0, clip);
}

bool markup_from_annotation(PdfDocument& document, size_t page_index, const PdfObject& annotation,
                            Markup& markup)
{
    markup = Markup{};
    if (page_index >= document.pages.size())
    {
        return false;
    }
    markup.page_index = page_index;
    Matrix to_display = pdf_render_page_matrix(document.pages[page_index], DISPLAY_DPI);

    const PdfObject* subtype = pdf_dictionary_get_resolved(document, annotation, "Subtype");
    const PdfObject* subject = pdf_dictionary_get_resolved(document, annotation, "Subj");
    if (subject->type == PdfType::STRING)
    {
        markup.subject = pdf_text_to_utf8(subject->text);
    }

    if (pdf_is_name(subtype, "FreeText"))
    {
        markup.kind = MarkupKind::TEXT;
        const PdfObject* contents = pdf_dictionary_get_resolved(document, annotation, "Contents");
        markup.text = contents->type == PdfType::STRING ? pdf_text_to_utf8(contents->text) : "";
        const PdfObject* appearance = pdf_dictionary_get_resolved(document, annotation, "DA");
        read_default_appearance(appearance->type == PdfType::STRING ? appearance->text : "",
                                markup);
        const PdfObject* style = pdf_dictionary_get_resolved(document, annotation, "DS");
        read_default_style(style->type == PdfType::STRING ? style->text : "", markup);

        double rect[4];
        if (!read_number_array(document, pdf_dictionary_get(annotation, "Rect"), rect, 4))
        {
            return false;
        }
        Point corners[4] = {
            { rect[0], rect[1] }, { rect[2], rect[1] }, { rect[0], rect[3] }, { rect[2], rect[3] }
        };
        double min_x = 1e300;
        double min_y = 1e300;
        double max_x = -1e300;
        double max_y = -1e300;
        for (Point corner : corners)
        {
            Point p = matrix_apply(to_display, corner);
            min_x = std::fmin(min_x, p.x);
            min_y = std::fmin(min_y, p.y);
            max_x = std::fmax(max_x, p.x);
            max_y = std::fmax(max_y, p.y);
        }
        markup.x = min_x;
        markup.y = min_y;
        markup.width = max_x - min_x;
        markup.height = max_y - min_y;
        return true;
    }

    bool is_ink = pdf_is_name(subtype, "Ink");
    bool is_line = pdf_is_name(subtype, "Line");
    if (!is_ink && !is_line)
    {
        return false;
    }

    markup.kind = is_ink ? MarkupKind::INK : MarkupKind::LINE;
    double color[3] = { 0.0, 0.0, 0.0 };
    if (read_number_array(document, pdf_dictionary_get(annotation, "C"), color, 3))
    {
        markup.color = { color[0], color[1], color[2] };
    }
    markup.line_width = 1.0;
    const PdfObject* border = pdf_dictionary_get_resolved(document, annotation, "BS");
    if (border->type == PdfType::DICTIONARY)
    {
        pdf_get_number(pdf_dictionary_get_resolved(document, *border, "W"), markup.line_width);
    }

    if (is_line)
    {
        double points[4];
        if (!read_number_array(document, pdf_dictionary_get(annotation, "L"), points, 4))
        {
            return false;
        }
        markup.strokes.push_back({ matrix_apply(to_display, { points[0], points[1] }),
                                   matrix_apply(to_display, { points[2], points[3] }) });
    }
    else
    {
        const PdfObject* ink_list = pdf_dictionary_get_resolved(document, annotation, "InkList");
        if (ink_list->type != PdfType::ARRAY)
        {
            return false;
        }
        for (const PdfObject& item : ink_list->items)
        {
            const PdfObject* stroke_object = pdf_resolve(document, &item);
            if (stroke_object->type != PdfType::ARRAY)
            {
                continue;
            }
            std::vector<Point> stroke;
            for (size_t i = 0; i + 1 < stroke_object->items.size(); i += 2)
            {
                double x = 0.0;
                double y = 0.0;
                pdf_get_number(pdf_resolve(document, &stroke_object->items[i]), x);
                pdf_get_number(pdf_resolve(document, &stroke_object->items[i + 1]), y);
                stroke.push_back(matrix_apply(to_display, { x, y }));
            }
            if (!stroke.empty())
            {
                markup.strokes.push_back(stroke);
            }
        }
    }
    if (markup.strokes.empty())
    {
        return false;
    }
    markup_fit_strokes(markup);
    return true;
}

// The default style string (ISO 32000-1 §12.7.3.4, CSS declarations such as "font: Helvetica
// 8pt; color:#0255D6"): its colour wins over /DA's when present. Bluebeam writes black in /DA
// and the colour the text is shown in here.
static void read_default_style(const std::string& text, Markup& markup)
{
    size_t at = text.find("color:");
    while (at != std::string::npos && at > 0 && text[at - 1] == '-')
    {
        at = text.find("color:", at + 1); // not background-color
    }
    if (at == std::string::npos)
    {
        return;
    }
    size_t hash = text.find_first_not_of(' ', at + 6);
    if (hash == std::string::npos || text[hash] != '#' || hash + 7 > text.size())
    {
        return;
    }
    uint32_t value = 0;
    for (size_t i = hash + 1; i < hash + 7; i++)
    {
        char c = text[i];
        int digit = c >= '0' && c <= '9'   ? c - '0'
                    : c >= 'a' && c <= 'f' ? c - 'a' + 10
                    : c >= 'A' && c <= 'F' ? c - 'A' + 10
                                           : -1;
        if (digit < 0)
        {
            return;
        }
        value = value * 16 + (uint32_t)digit;
    }
    markup.color = { ((value >> 16) & 0xFF) / 255.0, ((value >> 8) & 0xFF) / 255.0,
                     (value & 0xFF) / 255.0 };
}

// "r g b rg /Font size Tf" (§12.7.3.3): the colour and size, if present.
static void read_default_appearance(const std::string& text, Markup& markup)
{
    std::vector<double> numbers;
    size_t position = 0;
    while (position < text.size())
    {
        while (position < text.size() && text[position] == ' ')
        {
            position++;
        }
        size_t end = text.find(' ', position);
        if (end == std::string::npos)
        {
            end = text.size();
        }
        std::string word = text.substr(position, end - position);
        position = end;

        char* number_end = nullptr;
        double value = strtod(word.c_str(), &number_end);
        if (!word.empty() && *number_end == '\0')
        {
            numbers.push_back(value);
            continue;
        }
        if (word == "rg" && numbers.size() >= 3)
        {
            size_t n = numbers.size();
            markup.color = { numbers[n - 3], numbers[n - 2], numbers[n - 1] };
        }
        else if (word == "g" && !numbers.empty())
        {
            double gray = numbers.back();
            markup.color = { gray, gray, gray };
        }
        else if (word == "Tf" && !numbers.empty() && numbers.back() > 0.0)
        {
            markup.font_size = numbers.back();
        }
        if (word[0] != '/')
        {
            numbers.clear();
        }
    }
}

static bool read_number_array(PdfDocument& document, const PdfObject* object, double* values,
                              size_t count)
{
    const PdfObject* array = pdf_resolve(document, object);
    if (array->type != PdfType::ARRAY || array->items.size() < count)
    {
        return false;
    }
    for (size_t i = 0; i < count; i++)
    {
        if (!pdf_get_number(pdf_resolve(document, &array->items[i]), values[i]))
        {
            return false;
        }
    }
    return true;
}

bool markup_write(PdfDocument& document, const std::vector<Markup>& markups,
                  const std::vector<MarkupChange>& changes, time_t changed_at,
                  std::vector<uint8_t>& out)
{
    // Inserted pages get object numbers while the update is built; the document keeps its
    // in-memory pages either way (after a save the file is opened again).
    std::vector<PdfPage> pages = document.pages;
    bool written = write_update(document, markups, changes, changed_at, out);
    document.pages = pages;
    return written;
}

// markup_write's work: inserted pages first, so markups on them can point at them.
static bool write_update(PdfDocument& document, const std::vector<Markup>& markups,
                         const std::vector<MarkupChange>& changes, time_t changed_at,
                         std::vector<uint8_t>& out)
{
    PdfUpdate update;
    pdf_update_init(document, update);
    if (!pdf_pages_write(document, update))
    {
        return false;
    }
    std::vector<std::vector<int>> added(document.pages.size());
    std::vector<std::vector<int>> removed(document.pages.size());

    std::string changed_date;
    if (!pdf_date_from_time(changed_at, changed_date))
    {
        log_error("can't convert the change time to a date");
        return false;
    }
    for (const MarkupChange& change : changes)
    {
        if (!change_numbers_ok(change))
        {
            log_error("can't change markup object %d: its position isn't a usable number",
                      change.number);
            return false;
        }
        if (change.page_index >= document.pages.size() || change.number <= 0)
        {
            log_error("can't change markup object %d: not a numbered markup on a page",
                      change.number);
            return false;
        }
        if (change.deleted)
        {
            removed[change.page_index].push_back(change.number);
            continue;
        }
        if (markup_change_moves(change))
        {
            if (!change_existing(document, change, changed_date, update))
            {
                return false;
            }
        }
    }

    for (size_t i = 0; i < markups.size(); i++)
    {
        const Markup& markup = markups[i];
        if (!markup_numbers_ok(markup))
        {
            log_error("a markup's position or size isn't a usable number; nothing written");
            return false;
        }
        if (markup.page_index >= document.pages.size())
        {
            log_error("markup on page %zu, but the document has %zu pages", markup.page_index + 1,
                      document.pages.size());
            return false;
        }
        const PdfPage& page = document.pages[markup.page_index];

        Matrix to_page;
        if (!matrix_invert(pdf_render_page_matrix(page, DISPLAY_DPI), to_page))
        {
            log_error("page %zu has an empty page box", markup.page_index + 1);
            return false;
        }

        std::string created;
        std::string modified;
        if (!pdf_date_from_time(markup.created, created) ||
            !pdf_date_from_time(markup.modified, modified))
        {
            log_error("can't convert the markup time to a date");
            return false;
        }

        // §12.5.2, Table 164 and §12.5.6.2, Table 170: keys every markup gets.
        PdfObject annotation = pdf_make_dictionary();
        pdf_dictionary_set(annotation, "Type", pdf_make_name("Annot"));
        pdf_dictionary_set(annotation, "T", pdf_make_string(pdf_text_from_utf8(markup.author)));
        pdf_dictionary_set(annotation, "Subj",
                           pdf_make_string(pdf_text_from_utf8(markup.subject)));
        pdf_dictionary_set(annotation, "CreationDate", pdf_make_string(created));
        pdf_dictionary_set(annotation, "M", pdf_make_string(modified));
        pdf_dictionary_set(annotation, "F", pdf_make_int(ANNOTATION_FLAG_PRINT));
        pdf_dictionary_set(annotation, "P", pdf_make_reference(page.number, page.generation));

        if (markup.kind == MarkupKind::TEXT)
        {
            build_text(markup, page, to_page, update, annotation);
        }
        else if (markup.kind == MarkupKind::SNAPSHOT)
        {
            if (!build_snapshot(markup, page, to_page, update, annotation))
            {
                return false;
            }
        }
        else
        {
            build_strokes(markup, to_page, update, annotation);
        }
        // /NM must be unique on the page: the annotation's own object number is unique in the
        // whole file. It is the number pdf_update_add gives it next.
        char name[64];
        snprintf(name, sizeof(name), "pdf-%d", update.next_number);
        pdf_dictionary_set(annotation, "NM", pdf_make_string(name));
        added[markup.page_index].push_back(pdf_update_add(update, annotation));
    }

    for (size_t page_index = 0; page_index < added.size(); page_index++)
    {
        bool page_changed = !added[page_index].empty() || !removed[page_index].empty();
        if (page_changed &&
            !update_page_annotations(document, document.pages[page_index], added[page_index],
                                     removed[page_index], update))
        {
            return false;
        }
    }

    return pdf_update_write(document, update, out);
}

// Text in WinAnsiEncoding, the encoding of the appearance's Helvetica font. Characters it
// doesn't have become '?'.
static std::string win_ansi_bytes(const std::string& utf8)
{
    std::vector<uint32_t> characters;
    utf8_decode(utf8, characters);
    std::string bytes;
    for (uint32_t character : characters)
    {
        uint8_t code = UNKNOWN_CHARACTER;
        if (!encoding_unicode_to_win_ansi(character, code))
        {
            code = UNKNOWN_CHARACTER;
        }
        bytes.push_back((char)code);
    }
    return bytes;
}

static double text_width(const PdfFont& font, const std::string& bytes, double size)
{
    double width = 0.0;
    for (char c : bytes)
    {
        width += pdf_font_advance(font, (uint8_t)c);
    }
    return width * size;
}

static PdfObject number_array(const double* values, size_t count)
{
    PdfObject array = pdf_make_array();
    for (size_t i = 0; i < count; i++)
    {
        array.items.push_back(pdf_make_real(values[i]));
    }
    return array;
}

// Colour components rounded to 4 decimals: far finer than any screen or printer shows.
static double color_component(double value)
{
    return std::round(value * COLOR_PRECISION) / COLOR_PRECISION;
}

static PdfObject color_array(Color color)
{
    double values[3] = { color_component(color.r), color_component(color.g),
                         color_component(color.b) };
    return number_array(values, 3);
}

static std::string color_operator(Color color, const char* op)
{
    return number_text(color_component(color.r)) + " " + number_text(color_component(color.g)) +
           " " + number_text(color_component(color.b)) + " " + op;
}

static std::string number_text(double value)
{
    std::string text;
    pdf_serialize(pdf_make_real(value), text);
    return text;
}

// The box's four corners in page coordinates, and their bounds as a /Rect.
static void display_box_to_rect(const Markup& markup, const Matrix& to_page, double rect[4])
{
    Point corners[4] = { { markup.x, markup.y },
                         { markup.x + markup.width, markup.y },
                         { markup.x, markup.y + markup.height },
                         { markup.x + markup.width, markup.y + markup.height } };
    rect[0] = rect[1] = 1e300;
    rect[2] = rect[3] = -1e300;
    for (Point corner : corners)
    {
        Point p = matrix_apply(to_page, corner);
        rect[0] = std::fmin(rect[0], p.x);
        rect[1] = std::fmin(rect[1], p.y);
        rect[2] = std::fmax(rect[2], p.x);
        rect[3] = std::fmax(rect[3], p.y);
    }
}

// FreeText (§12.5.6.6). The appearance is drawn upright in its own box; its /Matrix turns it by
// the page's /Rotate (counter-clockwise), so it is upright again when the page is shown turned.
static void build_text(const Markup& markup, const PdfPage& page, const Matrix& to_page,
                       PdfUpdate& update, PdfObject& annotation)
{
    double size = markup.font_size;
    std::string bytes = win_ansi_bytes(markup.text);
    std::string string_text;
    pdf_serialize(pdf_make_string(bytes), string_text);

    std::string content = "q BT " + color_operator(markup.color, "rg") + " /" +
                          TEXT_FONT_RESOURCE + " " + number_text(size) + " Tf " +
                          number_text(TEXT_PADDING * size) + " " +
                          number_text(TEXT_BASELINE * size) + " Td " + string_text + " Tj ET Q";

    // §9.6.2.2: Helvetica is a standard font; viewers supply it, so it isn't embedded.
    PdfObject font = pdf_make_dictionary();
    pdf_dictionary_set(font, "Type", pdf_make_name("Font"));
    pdf_dictionary_set(font, "Subtype", pdf_make_name("Type1"));
    pdf_dictionary_set(font, "BaseFont", pdf_make_name(TEXT_FONT));
    pdf_dictionary_set(font, "Encoding", pdf_make_name("WinAnsiEncoding"));
    PdfObject fonts = pdf_make_dictionary();
    pdf_dictionary_set(fonts, TEXT_FONT_RESOURCE, font);
    PdfObject resources = pdf_make_dictionary();
    pdf_dictionary_set(resources, "Font", fonts);

    double matrix[6];
    rotation_matrix(page, matrix);
    double box[4] = { 0.0, 0.0, markup.width, markup.height };

    PdfObject appearance = pdf_make_dictionary();
    appearance.type = PdfType::STREAM;
    pdf_dictionary_set(appearance, "Type", pdf_make_name("XObject"));
    pdf_dictionary_set(appearance, "Subtype", pdf_make_name("Form"));
    pdf_dictionary_set(appearance, "BBox", number_array(box, 4));
    pdf_dictionary_set(appearance, "Matrix", number_array(matrix, 6));
    pdf_dictionary_set(appearance, "Resources", resources);
    appearance.stream.assign(content.begin(), content.end());
    int appearance_number = pdf_update_add(update, appearance);

    double rect[4];
    display_box_to_rect(markup, to_page, rect);
    PdfObject appearances = pdf_make_dictionary();
    pdf_dictionary_set(appearances, "N", pdf_make_reference(appearance_number, 0));
    PdfObject border = pdf_make_dictionary();
    pdf_dictionary_set(border, "W", pdf_make_int(0));

    pdf_dictionary_set(annotation, "Subtype", pdf_make_name("FreeText"));
    pdf_dictionary_set(annotation, "Rect", number_array(rect, 4));
    pdf_dictionary_set(annotation, "Contents", pdf_make_string(pdf_text_from_utf8(markup.text)));
    pdf_dictionary_set(annotation, "DA",
                       pdf_make_string(color_operator(markup.color, "rg") + " /" +
                                       TEXT_FONT_RESOURCE + " " + number_text(size) + " Tf"));
    pdf_dictionary_set(annotation, "Q", pdf_make_int(0));
    pdf_dictionary_set(annotation, "BS", border);
    pdf_dictionary_set(annotation, "AP", appearances);
}

// Ink (§12.5.6.13) and Line (§12.5.6.7): /InkList or /L hold the points in page coordinates;
// the appearance draws them as round-capped lines in the same coordinates.
static void build_strokes(const Markup& markup, const Matrix& to_page, PdfUpdate& update,
                          PdfObject& annotation)
{
    PdfObject ink_list = pdf_make_array();
    std::string content = "q " + number_text(markup.line_width) + " w 1 J 1 j " +
                          color_operator(markup.color, "RG") + "\n";
    double bounds[4] = { 1e300, 1e300, -1e300, -1e300 };

    for (const std::vector<Point>& stroke : markup.strokes)
    {
        PdfObject points = pdf_make_array();
        for (size_t i = 0; i < stroke.size(); i++)
        {
            Point p = matrix_apply(to_page, { markup.x + stroke[i].x, markup.y + stroke[i].y });
            points.items.push_back(pdf_make_real(p.x));
            points.items.push_back(pdf_make_real(p.y));
            bounds[0] = std::fmin(bounds[0], p.x);
            bounds[1] = std::fmin(bounds[1], p.y);
            bounds[2] = std::fmax(bounds[2], p.x);
            bounds[3] = std::fmax(bounds[3], p.y);
            content += number_text(p.x) + " " + number_text(p.y) + (i == 0 ? " m " : " l ");
        }
        if (stroke.size() == 1)
        {
            // A single point: a zero-length line, drawn as a dot by the round cap.
            Point p = matrix_apply(to_page, { markup.x + stroke[0].x, markup.y + stroke[0].y });
            content += number_text(p.x) + " " + number_text(p.y) + " l ";
        }
        content += "S\n";
        ink_list.items.push_back(points);
    }
    content += "Q";

    // The box includes the pen's width so round ends aren't cut off.
    double margin = markup.line_width;
    double rect[4] = { bounds[0] - margin, bounds[1] - margin, bounds[2] + margin,
                       bounds[3] + margin };
    if (markup.strokes.empty())
    {
        display_box_to_rect(markup, to_page, rect);
    }

    PdfObject appearance = pdf_make_dictionary();
    appearance.type = PdfType::STREAM;
    pdf_dictionary_set(appearance, "Type", pdf_make_name("XObject"));
    pdf_dictionary_set(appearance, "Subtype", pdf_make_name("Form"));
    pdf_dictionary_set(appearance, "BBox", number_array(rect, 4));
    appearance.stream.assign(content.begin(), content.end());
    int appearance_number = pdf_update_add(update, appearance);

    PdfObject appearances = pdf_make_dictionary();
    pdf_dictionary_set(appearances, "N", pdf_make_reference(appearance_number, 0));
    PdfObject border = pdf_make_dictionary();
    pdf_dictionary_set(border, "W", pdf_make_real(markup.line_width));

    pdf_dictionary_set(annotation, "Rect", number_array(rect, 4));
    if (markup.kind == MarkupKind::LINE && !ink_list.items.empty() &&
        ink_list.items[0].items.size() >= 4)
    {
        // §12.5.6.7: a line's two end points.
        PdfObject end_points = pdf_make_array();
        for (size_t i = 0; i < 4; i++)
        {
            end_points.items.push_back(ink_list.items[0].items[i]);
        }
        pdf_dictionary_set(annotation, "Subtype", pdf_make_name("Line"));
        pdf_dictionary_set(annotation, "L", end_points);
    }
    else
    {
        pdf_dictionary_set(annotation, "Subtype", pdf_make_name("Ink"));
        pdf_dictionary_set(annotation, "InkList", ink_list);
    }
    pdf_dictionary_set(annotation, "C", color_array(markup.color));
    pdf_dictionary_set(annotation, "BS", border);
    pdf_dictionary_set(annotation, "AP", appearances);
}

// The page gets its own inline /Annots: the existing entries minus the removed ones, plus the
// new markups. An indirect /Annots array may be shared by other pages, so it isn't changed. If
// /Annots can't be read, nothing is changed and false is returned, so existing markups are
// never dropped by accident.
static bool update_page_annotations(PdfDocument& document, const PdfPage& page,
                                    const std::vector<int>& added, const std::vector<int>& removed,
                                    PdfUpdate& update)
{
    // The page as this update leaves it: an inserted page is only in the update.
    const PdfObject* page_object = pdf_update_find(update, page.number);
    if (page_object == nullptr)
    {
        page_object = pdf_document_get(document, page.number);
    }
    const PdfObject* annotations = pdf_dictionary_get(*page_object, "Annots");

    PdfObject array = pdf_make_array();
    if (annotations != nullptr)
    {
        const PdfObject* existing = pdf_resolve(document, annotations);
        if (existing->type != PdfType::ARRAY)
        {
            log_error("page object %d: /Annots is a %s, not an array; not changing it",
                      page.number, pdf_type_name(existing->type));
            return false;
        }
        for (const PdfObject& item : existing->items)
        {
            bool remove = false;
            for (int number : removed)
            {
                remove =
                    remove || (item.type == PdfType::REFERENCE && item.reference_number == number);
            }
            if (!remove)
            {
                array.items.push_back(item);
            }
        }
    }

    for (int number : added)
    {
        array.items.push_back(pdf_make_reference(number, 0));
    }
    PdfObject updated_page = *page_object;
    pdf_dictionary_set(updated_page, "Annots", array);
    pdf_update_replace(update, page.number, page.generation, updated_page);
    return true;
}

// Moves and scales an existing markup: the change in display points becomes a page-space
// transform (through the page's rotation and scale), applied to /Rect and to every key holding
// page coordinates. The appearance stream is fitted to /Rect (§12.5.5), so it follows unchanged.
static bool change_existing(PdfDocument& document, const MarkupChange& change,
                            const std::string& changed_date, PdfUpdate& update)
{
    const PdfObject* existing = pdf_document_get(document, change.number);
    if (existing->type != PdfType::DICTIONARY)
    {
        log_error("markup object %d can't be read", change.number);
        return false;
    }

    Matrix to_display = pdf_render_page_matrix(document.pages[change.page_index], DISPLAY_DPI);
    Matrix to_page;
    if (!matrix_invert(to_display, to_page))
    {
        return false;
    }
    // Display p -> (p - box) * scale + box + move.
    Matrix in_display = matrix_multiply(
        matrix_multiply(matrix_translate(-change.box_x, -change.box_y),
                        matrix_scaling(change.scale_x, change.scale_y)),
        matrix_translate(change.box_x + change.move_x, change.box_y + change.move_y));
    Matrix transform = matrix_multiply(matrix_multiply(to_display, in_display), to_page);

    PdfObject changed = *existing;
    const char* flat_keys[] = { "Rect", "L", "Vertices", "QuadPoints", "CL" };
    for (size_t i = 0; i < changed.keys.size(); i++)
    {
        PdfObject& value = changed.items[i];
        if (value.type != PdfType::ARRAY)
        {
            continue;
        }
        for (const char* key : flat_keys)
        {
            if (changed.keys[i] == key)
            {
                transform_pairs(value, transform);
            }
        }
        if (changed.keys[i] == "Rect")
        {
            normalize_rect(value);
        }
        if (changed.keys[i] == "InkList")
        {
            for (PdfObject& stroke : value.items)
            {
                if (stroke.type == PdfType::ARRAY)
                {
                    transform_pairs(stroke, transform);
                }
            }
        }
    }

    // Text is only scaled uniformly; its font size in /DA (§12.7.3.3) follows, so a viewer that
    // draws the text again from /DA gets the same size as the stretched appearance.
    const PdfObject* appearance = pdf_dictionary_get(changed, "DA");
    if (change.scale_x == change.scale_y && change.scale_x != 1.0 && appearance != nullptr &&
        appearance->type == PdfType::STRING)
    {
        pdf_dictionary_set(changed, "DA",
                           pdf_make_string(scale_font_size(appearance->text, change.scale_x)));
    }

    pdf_dictionary_set(changed, "M", pdf_make_string(changed_date));
    pdf_update_replace(update, change.number, change.generation, changed);
    return true;
}

// Applies m to an array of x y pairs. Pairs that aren't two numbers are left alone.
static void transform_pairs(PdfObject& array, const Matrix& m)
{
    for (size_t i = 0; i + 1 < array.items.size(); i += 2)
    {
        Point p;
        if (pdf_get_number(&array.items[i], p.x) && pdf_get_number(&array.items[i + 1], p.y))
        {
            Point q = matrix_apply(m, p);
            array.items[i] = pdf_make_real(q.x);
            array.items[i + 1] = pdf_make_real(q.y);
        }
    }
}

// A rectangle as [left bottom right top] again (a flip or rotation can swap its corners).
// §7.9.5.
static void normalize_rect(PdfObject& rect)
{
    double values[4] = {};
    for (size_t i = 0; i < 4; i++)
    {
        if (rect.items.size() != 4 || !pdf_get_number(&rect.items[i], values[i]))
        {
            return;
        }
    }
    rect.items[0] = pdf_make_real(std::fmin(values[0], values[2]));
    rect.items[1] = pdf_make_real(std::fmin(values[1], values[3]));
    rect.items[2] = pdf_make_real(std::fmax(values[0], values[2]));
    rect.items[3] = pdf_make_real(std::fmax(values[1], values[3]));
}

// The default appearance string with the size operand of its Tf operator multiplied by factor.
// Left as it is if it has no "<size> Tf". Tokens are split at white space (§7.2.2), enough for
// /DA's "<font> <size> Tf" (a name can't contain white space).
static std::string scale_font_size(const std::string& appearance, double factor)
{
    // Start and end of every token.
    std::vector<size_t> starts;
    std::vector<size_t> ends;
    size_t i = 0;
    while (i < appearance.size())
    {
        while (i < appearance.size() && isspace((unsigned char)appearance[i]))
        {
            i++;
        }
        if (i == appearance.size())
        {
            break;
        }
        starts.push_back(i);
        while (i < appearance.size() && !isspace((unsigned char)appearance[i]))
        {
            i++;
        }
        ends.push_back(i);
    }

    for (size_t token = 1; token < starts.size(); token++)
    {
        if (appearance.compare(starts[token], ends[token] - starts[token], "Tf") != 0)
        {
            continue;
        }
        std::string size_text =
            appearance.substr(starts[token - 1], ends[token - 1] - starts[token - 1]);
        char* end = nullptr;
        double size = strtod(size_text.c_str(), &end);
        if (end == size_text.c_str() || *end != '\0')
        {
            return appearance;
        }
        return appearance.substr(0, starts[token - 1]) + number_text(size * factor) +
               appearance.substr(ends[token - 1]);
    }
    return appearance;
}

// A snapshot: one rubber stamp annotation (§12.5.6.12) whose appearance is the copied form,
// turned like text so it is upright on a rotated page and fitted to /Rect (§12.5.5), which
// stretches it to the box. /IT /StampSnapshot is the stamp intent ISO 32000-2 defines.
static bool build_snapshot(const Markup& markup, const PdfPage& page, const Matrix& to_page,
                           PdfUpdate& update, PdfObject& annotation)
{
    PdfObject appearance;
    if (!snapshot_to_form(markup.snapshot, update, appearance))
    {
        log_error("a snapshot markup can't be written: its snapshot can't be read");
        return false;
    }
    double matrix[6];
    rotation_matrix(page, matrix);
    pdf_dictionary_set(appearance, "Matrix", number_array(matrix, 6));
    int appearance_number = pdf_update_add(update, appearance);

    double rect[4];
    display_box_to_rect(markup, to_page, rect);
    PdfObject appearances = pdf_make_dictionary();
    pdf_dictionary_set(appearances, "N", pdf_make_reference(appearance_number, 0));
    pdf_dictionary_set(annotation, "Subtype", pdf_make_name("Stamp"));
    pdf_dictionary_set(annotation, "IT", pdf_make_name("StampSnapshot"));
    pdf_dictionary_set(annotation, "Rect", number_array(rect, 4));
    pdf_dictionary_set(annotation, "AP", appearances);
    return true;
}

// An appearance /Matrix that turns display-upright content by the page's /Rotate, so it
// reads upright on screen.
static void rotation_matrix(const PdfPage& page, double matrix[6])
{
    double cos_values[4] = { 1.0, 0.0, -1.0, 0.0 };
    double sin_values[4] = { 0.0, 1.0, 0.0, -1.0 };
    int turn = page.rotate / 90;
    matrix[0] = cos_values[turn];
    matrix[1] = sin_values[turn];
    matrix[2] = -sin_values[turn];
    matrix[3] = cos_values[turn];
    matrix[4] = 0.0;
    matrix[5] = 0.0;
}

// The snapshot rendered into width x height pixels of bitmap at (x, y).
static void draw_snapshot(const Markup& markup, int x, int y, int width, int height,
                          Bitmap& bitmap)
{
    Bitmap drawn;
    if (!snapshot_draw(markup.snapshot, width, height, drawn))
    {
        return;
    }
    for (int row = 0; row < drawn.height; row++)
    {
        size_t from = (size_t)row * (size_t)drawn.width * 4;
        size_t to = ((size_t)(y + row) * (size_t)bitmap.width + (size_t)x) * 4;
        std::copy(drawn.pixels.begin() + (ptrdiff_t)from,
                  drawn.pixels.begin() + (ptrdiff_t)(from + (size_t)drawn.width * 4),
                  bitmap.pixels.begin() + (ptrdiff_t)to);
    }
}

// Positions, sizes and points must be finite and within reach of any page: NaN or infinity
// (or 1e300) would be written into the file as nonsense numbers.
static bool number_ok(double value)
{
    return std::isfinite(value) && std::fabs(value) <= MAX_COORDINATE;
}

static bool markup_numbers_ok(const Markup& markup)
{
    bool ok = number_ok(markup.x) && number_ok(markup.y) && number_ok(markup.width) &&
              number_ok(markup.height) && number_ok(markup.font_size) &&
              number_ok(markup.line_width);
    for (const std::vector<Point>& stroke : markup.strokes)
    {
        for (const Point& p : stroke)
        {
            ok = ok && number_ok(p.x) && number_ok(p.y);
        }
    }
    return ok;
}

static bool change_numbers_ok(const MarkupChange& change)
{
    return number_ok(change.move_x) && number_ok(change.move_y) && number_ok(change.box_x) &&
           number_ok(change.box_y) && number_ok(change.scale_x) && number_ok(change.scale_y);
}
