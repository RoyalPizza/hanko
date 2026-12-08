#include "stamp/markup.hpp"

#include "font/font_encoding.hpp"
#include "log.hpp"
#include "pdf/pdf_date.hpp"
#include "pdf/pdf_serialize.hpp"
#include "pdf/pdf_text.hpp"
#include "pdf/pdf_writer.hpp"
#include "render/pdf_render.hpp"
#include "utf8.hpp"

#include <cmath>
#include <cstdio>

constexpr double DISPLAY_DPI = 72.0;         // display points: one unit per point
constexpr double TEXT_PADDING = 0.2;         // of the font size, left and right
constexpr double TEXT_HEIGHT = 1.3;          // of the font size
constexpr double TEXT_BASELINE = 0.3;        // of the font size, above the box bottom
constexpr int64_t ANNOTATION_FLAG_PRINT = 4; // §12.5.3, Table 165
constexpr uint8_t UNKNOWN_CHARACTER = '?';
constexpr double COLOR_PRECISION = 10000.0;
constexpr const char* TEXT_FONT = "Helvetica";
constexpr const char* TEXT_FONT_RESOURCE = "Helv";

static std::string win_ansi_bytes(const std::string& utf8);
static double text_width(const PdfFont& font, const std::string& bytes, double size);
static PdfObject number_array(const double* values, size_t count);
static double color_component(double value);
static PdfObject color_array(Color color);
static std::string color_operator(Color color, const char* op);
static std::string number_text(double value);
static void display_box_to_rect(const Markup& markup, const Matrix& to_page, double rect[4]);
static void build_text(const Markup& markup, const PdfPage& page, const Matrix& to_page,
                       PdfUpdate& update, PdfObject& annotation);
static void build_ink(const Markup& markup, const Matrix& to_page, PdfUpdate& update,
                      PdfObject& annotation);
static bool update_page_annotations(PdfDocument& document, const PdfPage& page,
                                    const std::vector<int>& added, const std::vector<int>& removed,
                                    PdfUpdate& update);
static bool move_existing(PdfDocument& document, const MarkupChange& change,
                          const std::string& changed_date, PdfUpdate& update);
static void shift_pairs(PdfObject& array, double dx, double dy);

bool markup_load_font(FontFiles& files, PdfFont& font)
{
    return pdf_font_load_system(TEXT_FONT, files, font);
}

void markup_from_template(const StampTemplate& stamp, const std::string& text,
                          const Settings& settings, time_t when, size_t page_index, double x,
                          double y, const PdfFont& font, Markup& markup)
{
    markup = Markup{};
    markup.page_index = page_index;
    markup.subject = stamp.name;
    markup.author = settings.author;
    markup.created = when;
    markup.modified = when;
    markup.color = stamp.color;

    if (stamp.kind == StampKind::TEXT)
    {
        markup.kind = MarkupKind::TEXT;
        markup.text = stamp.ask ? text : stamp_fill_text(stamp.text, settings, when);
        markup.font_size = stamp.size;
        double width = text_width(font, win_ansi_bytes(markup.text), stamp.size);
        markup.width = width + 2.0 * TEXT_PADDING * stamp.size;
        markup.height = TEXT_HEIGHT * stamp.size;
    }
    else
    {
        markup.kind = MarkupKind::INK;
        markup.line_width = stamp.line_width;
        markup.height = stamp.size;
        markup.width = stamp_ink_width(stamp) * stamp.size;
        for (const std::vector<Point>& stroke : stamp.strokes)
        {
            std::vector<Point> scaled;
            for (const Point& p : stroke)
            {
                scaled.push_back({ p.x * stamp.size, p.y * stamp.size });
            }
            markup.strokes.push_back(scaled);
        }
    }

    // Centred on the click.
    markup.x = x - markup.width / 2.0;
    markup.y = y - markup.height / 2.0;
}

bool markup_write(PdfDocument& document, const std::vector<Markup>& markups,
                  const std::vector<MarkupChange>& changes, time_t changed_at,
                  std::vector<uint8_t>& out)
{
    PdfUpdate update;
    pdf_update_init(document, update);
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
        if (change.move_x != 0.0 || change.move_y != 0.0)
        {
            if (!move_existing(document, change, changed_date, update))
            {
                return false;
            }
        }
    }

    for (size_t i = 0; i < markups.size(); i++)
    {
        const Markup& markup = markups[i];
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
        else
        {
            build_ink(markup, to_page, update, annotation);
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

    double cos_values[4] = { 1.0, 0.0, -1.0, 0.0 };
    double sin_values[4] = { 0.0, 1.0, 0.0, -1.0 };
    int turn = page.rotate / 90;
    double matrix[6] = {
        cos_values[turn], sin_values[turn], -sin_values[turn], cos_values[turn], 0.0, 0.0
    };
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

// Ink (§12.5.6.13): /InkList holds the strokes in page coordinates; the appearance draws them
// as round-capped lines in the same coordinates.
static void build_ink(const Markup& markup, const Matrix& to_page, PdfUpdate& update,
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

    pdf_dictionary_set(annotation, "Subtype", pdf_make_name("Ink"));
    pdf_dictionary_set(annotation, "Rect", number_array(rect, 4));
    pdf_dictionary_set(annotation, "InkList", ink_list);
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
    const PdfObject* page_object = pdf_document_get(document, page.number);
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

// Moves an existing markup: the display distance becomes a page-space distance (through the
// page's rotation and scale), added to /Rect and to every key holding page coordinates. The
// appearance stream maps to /Rect, so it moves along unchanged.
static bool move_existing(PdfDocument& document, const MarkupChange& change,
                          const std::string& changed_date, PdfUpdate& update)
{
    const PdfObject* existing = pdf_document_get(document, change.number);
    if (existing->type != PdfType::DICTIONARY)
    {
        log_error("markup object %d can't be read", change.number);
        return false;
    }

    Matrix to_page;
    if (!matrix_invert(pdf_render_page_matrix(document.pages[change.page_index], DISPLAY_DPI),
                       to_page))
    {
        return false;
    }
    double dx = to_page.a * change.move_x + to_page.c * change.move_y;
    double dy = to_page.b * change.move_x + to_page.d * change.move_y;

    PdfObject moved = *existing;
    const char* flat_keys[] = { "Rect", "L", "Vertices", "QuadPoints", "CL" };
    for (const char* key : flat_keys)
    {
        PdfObject* value = nullptr;
        for (size_t i = 0; i < moved.keys.size(); i++)
        {
            if (moved.keys[i] == key)
            {
                value = &moved.items[i];
            }
        }
        if (value != nullptr && value->type == PdfType::ARRAY)
        {
            shift_pairs(*value, dx, dy);
        }
    }
    for (size_t i = 0; i < moved.keys.size(); i++)
    {
        if (moved.keys[i] == "InkList" && moved.items[i].type == PdfType::ARRAY)
        {
            for (PdfObject& stroke : moved.items[i].items)
            {
                if (stroke.type == PdfType::ARRAY)
                {
                    shift_pairs(stroke, dx, dy);
                }
            }
        }
    }

    pdf_dictionary_set(moved, "M", pdf_make_string(changed_date));
    pdf_update_replace(update, change.number, change.generation, moved);
    return true;
}

// Adds (dx, dy) to an array of x y pairs. Non-numbers are left alone.
static void shift_pairs(PdfObject& array, double dx, double dy)
{
    for (size_t i = 0; i < array.items.size(); i++)
    {
        double value = 0.0;
        if (pdf_get_number(&array.items[i], value))
        {
            array.items[i] = pdf_make_real(value + (i % 2 == 0 ? dx : dy));
        }
    }
}
