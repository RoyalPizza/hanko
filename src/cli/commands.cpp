#include "cli/commands.hpp"

#include "file.hpp"
#include "log.hpp"
#include "pdf/pdf_date.hpp"
#include "pdf/pdf_document.hpp"
#include "pdf/pdf_object.hpp"
#include "pdf/pdf_pages.hpp"
#include "pdf/pdf_serialize.hpp"
#include "pdf/pdf_writer.hpp"
#include "render/bitmap.hpp"
#include "render/pdf_render.hpp"
#include "cli/tests.hpp"
#include "settings.hpp"
#include "stamp/markup.hpp"
#include "stamp/snapshot.hpp"
#include "stamp/stamp.hpp"

#include <cstdlib>
#include <ctime>

#include <cstdint>
#include <cmath>
#include <cstdio>
#include <string>

// Arrays and dictionaries longer than this are shortened in whole-file dumps.
constexpr size_t DUMP_SHORT_ITEMS = 16;
constexpr size_t DUMP_ALL_ITEMS = (size_t)-1;
constexpr double TEST_SQUARE_SIZE = 72.0; // one inch
constexpr double TEST_SQUARE_LINE_WIDTH = 2.0;
constexpr int64_t DEFAULT_RENDER_DPI = 96;
constexpr int64_t MIN_RENDER_DPI = 10;
constexpr int64_t MAX_RENDER_DPI = 1200;
constexpr int64_t MAX_RENDER_PIXELS = 200000000; // 800 MB of RGBA
constexpr double TEXT_STAMP_SIZE = 10.0;
constexpr Color TEXT_STAMP_COLOR = { 0.0, 0.0, 0.0 };
constexpr int64_t ANNOTATION_FLAG_PRINT = 4; // §12.5.3, Table 165

static bool parse_number(const std::string& text, int64_t& out);
static bool parse_points(const std::string& text, double& out);
static bool parse_page_number(const PdfDocument& document, const std::string& text, size_t& index);
static int dump_all(PdfDocument& document);
static int dump_object(PdfDocument& document, int64_t number, bool stream_only);
static int dump_annotations(PdfDocument& document, size_t page_index);
static void print_object(int number, int generation, const PdfObject& object, size_t max_items);
static int count_annotations(PdfDocument& document, const PdfPage& page);
static const char* xref_kind(const PdfDocument& document);
static bool add_test_annotation(PdfDocument& document, const PdfPage& page,
                                const std::string& date, PdfUpdate& update);
static bool link_annotation(PdfDocument& document, const PdfPage& page, int annotation_number,
                            PdfUpdate& update);
static PdfObject make_number_array(const double* values, size_t count);

int command_info(const std::vector<std::string>& arguments)
{
    if (arguments.size() != 1)
    {
        log_error("usage: hanko-cli info <file.pdf>");
        return EXIT_FAILED;
    }

    PdfDocument document;
    if (!pdf_document_open(arguments[0], document))
    {
        // The header may still have been readable (e.g. an encrypted file).
        if (document.version.major > 0)
        {
            log_output("version: %d.%d", document.version.major, document.version.minor);
        }
        return EXIT_FAILED;
    }

    log_output("version: %d.%d", document.version.major, document.version.minor);
    log_output("objects: %zu", document.xref.size());
    log_output("xref: %s%s", xref_kind(document),
               document.repaired ? " (damaged, rebuilt by scanning)" : "");
    log_output("pages: %zu", document.pages.size());
    for (size_t i = 0; i < document.pages.size(); i++)
    {
        const PdfPage& page = document.pages[i];
        log_output(
            "page %zu: object %d, media box [%g %g %g %g], crop box [%g %g %g %g], rotate %d, "
            "annotations %d",
            i + 1, page.number, page.media_box[0], page.media_box[1], page.media_box[2],
            page.media_box[3], page.crop_box[0], page.crop_box[1], page.crop_box[2],
            page.crop_box[3], page.rotate, count_annotations(document, page));
    }

    return EXIT_OK;
}

int command_dump(const std::vector<std::string>& arguments)
{
    if (arguments.empty() || arguments.size() > 3)
    {
        log_error("usage: hanko-cli dump <file.pdf> [trailer | <num> [stream] | annots <page>]");
        return EXIT_FAILED;
    }

    PdfDocument document;
    if (!pdf_document_open(arguments[0], document))
    {
        return EXIT_FAILED;
    }

    if (arguments.size() == 1)
    {
        return dump_all(document);
    }

    if (arguments[1] == "trailer" && arguments.size() == 2)
    {
        std::string text;
        pdf_serialize(document.trailer, text);
        log_output("trailer %s", text.c_str());
        return EXIT_OK;
    }

    if (arguments[1] == "annots" && arguments.size() == 3)
    {
        size_t page_index = 0;
        if (!parse_page_number(document, arguments[2], page_index))
        {
            return EXIT_FAILED;
        }
        return dump_annotations(document, page_index);
    }

    int64_t number = 0;
    if (!parse_number(arguments[1], number))
    {
        log_error("expected an object number, 'trailer' or 'annots': %s", arguments[1].c_str());
        return EXIT_FAILED;
    }

    bool stream_only = arguments.size() == 3 && arguments[2] == "stream";
    if (arguments.size() == 3 && !stream_only)
    {
        log_error("unknown dump option: %s", arguments[2].c_str());
        return EXIT_FAILED;
    }

    return dump_object(document, number, stream_only);
}

int command_annotate(const std::vector<std::string>& arguments)
{
    if (arguments.size() != 2 && arguments.size() != 3)
    {
        log_error("usage: hanko-cli annotate <in.pdf> <out.pdf> [page]");
        return EXIT_FAILED;
    }

    const std::string& in_path = arguments[0];
    const std::string& out_path = arguments[1];
    if (file_same(in_path, out_path))
    {
        log_error("the output must be a different file; originals are never modified");
        return EXIT_FAILED;
    }

    PdfDocument document;
    if (!pdf_document_open(in_path, document))
    {
        return EXIT_FAILED;
    }

    size_t page_index = 0;
    if (arguments.size() == 3 && !parse_page_number(document, arguments[2], page_index))
    {
        return EXIT_FAILED;
    }

    std::string date;
    if (!pdf_date_now(date))
    {
        log_error("can't read the system clock");
        return EXIT_FAILED;
    }

    PdfUpdate update;
    pdf_update_init(document, update);
    if (!add_test_annotation(document, document.pages[page_index], date, update))
    {
        return EXIT_FAILED;
    }

    std::vector<uint8_t> out;
    if (!pdf_update_write(document, update, out) || !file_write_all(out_path, out))
    {
        return EXIT_FAILED;
    }

    log_output("added a test annotation to page %zu, wrote %s (%zu bytes appended)",
               page_index + 1, out_path.c_str(), out.size() - document.data.size());
    return EXIT_OK;
}

int command_render(const std::vector<std::string>& arguments)
{
    std::vector<std::string> positional;
    bool annotations = true;
    for (const std::string& argument : arguments)
    {
        if (argument == "--no-annotations")
        {
            annotations = false;
        }
        else
        {
            positional.push_back(argument);
        }
    }
    if (positional.size() != 3 && positional.size() != 4)
    {
        log_error("usage: hanko-cli render <file.pdf> <page> <out.bmp> [dpi] [--no-annotations]");
        return EXIT_FAILED;
    }

    int64_t dpi = DEFAULT_RENDER_DPI;
    if (positional.size() == 4 &&
        (!parse_number(positional[3], dpi) || dpi < MIN_RENDER_DPI || dpi > MAX_RENDER_DPI))
    {
        log_error("dpi must be %d to %d: %s", (int)MIN_RENDER_DPI, (int)MAX_RENDER_DPI,
                  positional[3].c_str());
        return EXIT_FAILED;
    }

    PdfDocument document;
    if (!pdf_document_open(positional[0], document))
    {
        return EXIT_FAILED;
    }
    size_t page_index = 0;
    if (!parse_page_number(document, positional[1], page_index))
    {
        return EXIT_FAILED;
    }

    int width = 0;
    int height = 0;
    pdf_render_page_size(document.pages[page_index], (double)dpi, width, height);

    if ((int64_t)width * (int64_t)height > MAX_RENDER_PIXELS)
    {
        log_error("page %zu at %lld dpi would be %d x %d pixels; use a lower dpi", page_index + 1,
                  (long long)dpi, width, height);
        return EXIT_FAILED;
    }

    RenderCache cache;
    Bitmap bitmap;
    clock_t start = clock();
    pdf_render_page(document, cache, page_index, (double)dpi, IntRect{ 0, 0, width, height },
                    annotations, bitmap);
    double milliseconds = (double)(clock() - start) * 1000.0 / CLOCKS_PER_SEC;

    if (!bitmap_write_bmp(bitmap, positional[2]))
    {
        return EXIT_FAILED;
    }
    log_output("rendered page %zu at %lld dpi: %d x %d pixels in %.1f ms, wrote %s",
               page_index + 1, (long long)dpi, width, height, milliseconds, positional[2].c_str());
    return EXIT_OK;
}

int command_stamp(const std::vector<std::string>& arguments)
{
    if (arguments.size() != 6 && arguments.size() != 7)
    {
        log_error(
            "usage: hanko-cli stamp <in.pdf> <out.pdf> <page> <x> <y> <stamp> | text \"...\"");
        return EXIT_FAILED;
    }

    const std::string& in_path = arguments[0];
    const std::string& out_path = arguments[1];
    if (file_same(in_path, out_path))
    {
        log_error("the output must be a different file; originals are never modified");
        return EXIT_FAILED;
    }

    char* x_end = nullptr;
    char* y_end = nullptr;
    double x = strtod(arguments[3].c_str(), &x_end);
    double y = strtod(arguments[4].c_str(), &y_end);
    if (*x_end != '\0' || *y_end != '\0')
    {
        log_error("x and y must be numbers (points): %s %s", arguments[3].c_str(),
                  arguments[4].c_str());
        return EXIT_FAILED;
    }

    // "text" places plain text; any other name is a stamp from the stamps file.
    std::vector<Stamp> stamps;
    if (!stamps_load(stamps_path(), stamps))
    {
        stamps_default(stamps);
    }
    Stamp text_stamp;
    const Stamp* stamp = nullptr;
    if (arguments[5] == "text" && arguments.size() == 7)
    {
        Markup text;
        text.kind = MarkupKind::TEXT;
        text.text = arguments[6];
        text.font_size = TEXT_STAMP_SIZE;
        text.color = TEXT_STAMP_COLOR;
        text_stamp.name = "Text";
        text_stamp.markups.push_back(text);
        stamp = &text_stamp;
    }
    for (const Stamp& candidate : stamps)
    {
        if (stamp == nullptr && candidate.name == arguments[5])
        {
            stamp = &candidate;
        }
    }
    if (stamp == nullptr)
    {
        log_error("no stamp named \"%s\" (or use: text \"your text\")", arguments[5].c_str());
        for (const Stamp& candidate : stamps)
        {
            log_info("  stamp: %s", candidate.name.c_str());
        }
        return EXIT_FAILED;
    }

    PdfDocument document;
    if (!pdf_document_open(in_path, document))
    {
        return EXIT_FAILED;
    }
    size_t page_index = 0;
    if (!parse_page_number(document, arguments[2], page_index))
    {
        return EXIT_FAILED;
    }

    Settings settings;
    settings_load(settings_path(), settings);
    FontFiles files;
    PdfFont font;
    if (!markup_load_font(files, font))
    {
        log_error("can't load the text font");
        return EXIT_FAILED;
    }

    std::vector<Markup> placed;
    time_t now = time(nullptr);
    stamp_place(*stamp, settings, now, page_index, x, y, font, placed);
    std::vector<uint8_t> out;
    if (!markup_write(document, placed, {}, now, out) || !file_write_all(out_path, out))
    {
        return EXIT_FAILED;
    }

    log_output("stamped \"%s\" on page %zu at %g, %g; wrote %s", stamp->name.c_str(),
               page_index + 1, x, y, out_path.c_str());
    return EXIT_OK;
}

int command_snapshot(const std::vector<std::string>& arguments)
{
    if (arguments.size() != 11)
    {
        log_error("usage: hanko-cli snapshot <from.pdf> <page> <x> <y> <width> <height> <in.pdf> "
                  "<out.pdf> <page> <x> <y>");
        return EXIT_FAILED;
    }
    const std::string& in_path = arguments[6];
    const std::string& out_path = arguments[7];
    if (file_same(in_path, out_path) || file_same(arguments[0], out_path))
    {
        log_error("the output must be a different file; originals are never modified");
        return EXIT_FAILED;
    }
    double box[4] = {};
    double place[2] = {};
    const size_t box_arguments[4] = { 2, 3, 4, 5 };
    const size_t place_arguments[2] = { 9, 10 };
    for (size_t i = 0; i < 4; i++)
    {
        if (!parse_points(arguments[box_arguments[i]], box[i]))
        {
            return EXIT_FAILED;
        }
    }
    for (size_t i = 0; i < 2; i++)
    {
        if (!parse_points(arguments[place_arguments[i]], place[i]))
        {
            return EXIT_FAILED;
        }
    }

    PdfDocument from;
    size_t from_page = 0;
    std::vector<uint8_t> snapshot;
    if (!pdf_document_open(arguments[0], from) ||
        !parse_page_number(from, arguments[1], from_page) ||
        !snapshot_capture(from, from_page, box[0], box[1], box[2], box[3], snapshot))
    {
        return EXIT_FAILED;
    }

    PdfDocument document;
    size_t page_index = 0;
    if (!pdf_document_open(in_path, document) ||
        !parse_page_number(document, arguments[8], page_index))
    {
        return EXIT_FAILED;
    }
    Settings settings;
    settings_load(settings_path(), settings);
    Markup markup;
    markup.kind = MarkupKind::SNAPSHOT;
    markup.page_index = page_index;
    markup.subject = "Snapshot";
    markup.author = settings.author;
    markup.created = time(nullptr);
    markup.modified = markup.created;
    markup.snapshot = snapshot;
    markup.x = place[0];
    markup.y = place[1];
    markup.width = box[2];
    markup.height = box[3];
    std::vector<uint8_t> out;
    if (!markup_write(document, { markup }, {}, markup.created, out) ||
        !file_write_all(out_path, out))
    {
        return EXIT_FAILED;
    }
    log_output("placed a %gx%g snapshot of page %zu on page %zu at %g, %g; wrote %s", box[2],
               box[3], from_page + 1, page_index + 1, place[0], place[1], out_path.c_str());
    return EXIT_OK;
}

int command_save_stamp(const std::vector<std::string>& arguments)
{
    if (arguments.size() < 4)
    {
        log_error("usage: hanko-cli save-stamp <file.pdf> <page> <name> <annotation number>...");
        return EXIT_FAILED;
    }

    PdfDocument document;
    if (!pdf_document_open(arguments[0], document))
    {
        return EXIT_FAILED;
    }
    size_t page_index = 0;
    if (!parse_page_number(document, arguments[1], page_index))
    {
        return EXIT_FAILED;
    }
    const std::string& name = arguments[2];

    // The markups, in the order given.
    std::vector<PdfAnnotation> annotations;
    pdf_page_annotations(document, page_index, annotations);
    std::vector<Markup> markups;
    for (size_t i = 3; i < arguments.size(); i++)
    {
        int64_t number = 0;
        if (!parse_number(arguments[i], number))
        {
            log_error("not an annotation number: %s", arguments[i].c_str());
            return EXIT_FAILED;
        }
        const PdfAnnotation* found = nullptr;
        for (const PdfAnnotation& annotation : annotations)
        {
            if (annotation.number == number)
            {
                found = &annotation;
            }
        }
        Markup markup;
        if (found == nullptr ||
            !markup_from_annotation(document, page_index, *found->object, markup))
        {
            log_error("annotation %lld isn't a text, ink or line markup on page %zu",
                      (long long)number, page_index + 1);
            return EXIT_FAILED;
        }
        markups.push_back(markup);
    }

    Settings settings;
    settings_load(settings_path(), settings);
    Stamp stamp;
    stamp_from_markups(name, markups, settings, time(nullptr), stamp);

    // Into the stamps file (the defaults if there is none yet), replacing one of the same name.
    std::vector<Stamp> stamps;
    if (!stamps_load(stamps_path(), stamps))
    {
        stamps_default(stamps);
    }
    bool replaced = stamps_find(stamps, name) >= 0;
    stamps_put(stamps, stamp);
    if (!stamps_save(stamps_path(), stamps))
    {
        return EXIT_FAILED;
    }

    log_output("%s stamp \"%s\" (%zu markups) in %s", replaced ? "replaced" : "saved",
               name.c_str(), markups.size(), stamps_path().c_str());
    return EXIT_OK;
}

int command_add_page(const std::vector<std::string>& arguments)
{
    if (arguments.size() < 3)
    {
        log_error("usage: hanko-cli add-page <in.pdf> <out.pdf> <after page>...");
        return EXIT_FAILED;
    }
    const std::string& in_path = arguments[0];
    const std::string& out_path = arguments[1];
    if (file_same(in_path, out_path))
    {
        log_error("the output must be a different file; originals are never modified");
        return EXIT_FAILED;
    }

    PdfDocument document;
    if (!pdf_document_open(in_path, document))
    {
        return EXIT_FAILED;
    }
    for (size_t i = 2; i < arguments.size(); i++)
    {
        size_t after = 0;
        if (!parse_page_number(document, arguments[i], after) ||
            pdf_pages_insert_blank(document, after) < 0)
        {
            return EXIT_FAILED;
        }
    }

    std::vector<uint8_t> out;
    if (!markup_write(document, {}, {}, time(nullptr), out) || !file_write_all(out_path, out))
    {
        return EXIT_FAILED;
    }
    log_output("added %zu blank page(s); %zu pages; wrote %s", arguments.size() - 2,
               document.pages.size(), out_path.c_str());
    return EXIT_OK;
}

int command_export_stamps(const std::vector<std::string>& arguments)
{
    if (arguments.empty())
    {
        log_error("usage: hanko-cli export-stamps <out.hanko-stamps> [stamp name]...");
        return EXIT_FAILED;
    }
    std::vector<Stamp> stamps;
    if (!stamps_load(stamps_path(), stamps))
    {
        stamps_default(stamps);
    }
    std::vector<Stamp> chosen;
    for (size_t i = 1; i < arguments.size(); i++)
    {
        int index = stamps_find(stamps, arguments[i]);
        if (index < 0)
        {
            log_error("no stamp named \"%s\"", arguments[i].c_str());
            return EXIT_FAILED;
        }
        chosen.push_back(stamps[(size_t)index]);
    }
    if (arguments.size() == 1)
    {
        chosen = stamps;
    }
    if (!stamps_export(arguments[0], chosen))
    {
        return EXIT_FAILED;
    }
    log_output("exported %zu stamps to %s", chosen.size(), arguments[0].c_str());
    return EXIT_OK;
}

int command_import_stamps(const std::vector<std::string>& arguments)
{
    if (arguments.size() != 1)
    {
        log_error("usage: hanko-cli import-stamps <file.hanko-stamps>");
        return EXIT_FAILED;
    }
    std::vector<Stamp> imported;
    if (!stamps_import(arguments[0], imported))
    {
        return EXIT_FAILED;
    }
    std::vector<Stamp> stamps;
    if (!stamps_load(stamps_path(), stamps))
    {
        stamps_default(stamps);
    }
    for (const Stamp& stamp : imported)
    {
        stamps_put(stamps, stamp);
    }
    if (!stamps_save(stamps_path(), stamps))
    {
        return EXIT_FAILED;
    }
    log_output("imported %zu stamps into %s", imported.size(), stamps_path().c_str());
    return EXIT_OK;
}

int command_test(const std::vector<std::string>& arguments)
{
    if (!arguments.empty())
    {
        log_error("usage: hanko-cli test");
        return EXIT_FAILED;
    }

    int failures = tests_run();
    if (failures > 0)
    {
        log_error("%d test(s) failed", failures);
        return EXIT_FAILED;
    }

    log_output("all tests passed");
    return EXIT_OK;
}

// Decimal digits only.
static bool parse_number(const std::string& text, int64_t& out)
{
    if (text.empty() || text.size() > 18)
    {
        return false;
    }

    int64_t value = 0;
    for (char c : text)
    {
        if (c < '0' || c > '9')
        {
            return false;
        }
        value = value * 10 + (c - '0');
    }

    out = value;
    return true;
}

// 1-based page number on the command line, 0-based index out.
static bool parse_page_number(const PdfDocument& document, const std::string& text, size_t& index)
{
    int64_t number = 0;
    if (!parse_number(text, number) || number < 1 || (size_t)number > document.pages.size())
    {
        log_error("page must be 1 to %zu: %s", document.pages.size(), text.c_str());
        return false;
    }

    index = (size_t)(number - 1);
    return true;
}

static int dump_all(PdfDocument& document)
{
    std::string text;
    pdf_serialize_short(document.trailer, DUMP_SHORT_ITEMS, text);
    log_output("trailer %s", text.c_str());

    for (size_t number = 1; number < document.xref.size(); number++)
    {
        if (document.xref[number].type == PdfXrefType::FREE)
        {
            continue;
        }

        const PdfObject* object = pdf_document_get(document, (int)number);
        int generation = document.xref[number].type == PdfXrefType::OFFSET
                             ? document.xref[number].generation
                             : 0;
        print_object((int)number, generation, *object, DUMP_SHORT_ITEMS);
    }

    return EXIT_OK;
}

static int dump_object(PdfDocument& document, int64_t number, bool stream_only)
{
    if (number <= 0 || (size_t)number >= document.xref.size() ||
        document.xref[(size_t)number].type == PdfXrefType::FREE)
    {
        log_error("object %lld doesn't exist", number);
        return EXIT_FAILED;
    }

    const PdfObject* object = pdf_document_get(document, (int)number);
    if (!stream_only)
    {
        int generation = document.xref[(size_t)number].type == PdfXrefType::OFFSET
                             ? document.xref[(size_t)number].generation
                             : 0;
        print_object((int)number, generation, *object, DUMP_ALL_ITEMS);
        return EXIT_OK;
    }

    if (object->type != PdfType::STREAM)
    {
        log_error("object %lld is a %s, not a stream", number, pdf_type_name(object->type));
        return EXIT_FAILED;
    }

    std::vector<uint8_t> decoded;
    if (!pdf_document_decode_stream(document, *object, decoded))
    {
        return EXIT_FAILED;
    }

    if (!log_output_bytes(decoded.data(), decoded.size()))
    {
        log_error("can't write the stream to stdout");
        return EXIT_FAILED;
    }
    return EXIT_OK;
}

static int dump_annotations(PdfDocument& document, size_t page_index)
{
    const PdfPage& page = document.pages[page_index];
    const PdfObject* page_object = pdf_document_get(document, page.number);
    const PdfObject* annotations = pdf_dictionary_get_resolved(document, *page_object, "Annots");
    if (annotations->type != PdfType::ARRAY)
    {
        log_output("page %zu has no annotations", page_index + 1);
        return EXIT_OK;
    }

    log_output("page %zu: %zu annotations", page_index + 1, annotations->items.size());
    for (const PdfObject& item : annotations->items)
    {
        const PdfObject* annotation = pdf_resolve(document, &item);
        int number = item.type == PdfType::REFERENCE ? item.reference_number : 0;
        int generation = item.type == PdfType::REFERENCE ? item.reference_generation : 0;
        print_object(number, generation, *annotation, DUMP_SHORT_ITEMS);
    }

    return EXIT_OK;
}

static void print_object(int number, int generation, const PdfObject& object, size_t max_items)
{
    std::string text;
    pdf_serialize_short(object, max_items, text);
    if (object.type == PdfType::STREAM)
    {
        char buffer[64];
        snprintf(buffer, sizeof(buffer), " stream (%zu bytes)", object.stream.size());
        text += buffer;
    }

    log_output("%d %d obj %s", number, generation, text.c_str());
}

static int count_annotations(PdfDocument& document, const PdfPage& page)
{
    const PdfObject* page_object = pdf_document_get(document, page.number);
    const PdfObject* annotations = pdf_dictionary_get_resolved(document, *page_object, "Annots");
    return annotations->type == PdfType::ARRAY ? (int)annotations->items.size() : 0;
}

static const char* xref_kind(const PdfDocument& document)
{
    if (document.repaired)
    {
        return "rebuilt";
    }
    return document.last_xref_is_stream ? "stream" : "table";
}

// A red one-inch square in the middle of the visible page, with an appearance stream so every
// viewer draws the same thing (§12.5.5, §12.5.6.8).
static bool add_test_annotation(PdfDocument& document, const PdfPage& page,
                                const std::string& date, PdfUpdate& update)
{
    double center_x = (page.crop_box[0] + page.crop_box[2]) / 2.0;
    double center_y = (page.crop_box[1] + page.crop_box[3]) / 2.0;
    double half = TEST_SQUARE_SIZE / 2.0;
    double rect[4] = { center_x - half, center_y - half, center_x + half, center_y + half };
    double bounding_box[4] = { 0.0, 0.0, TEST_SQUARE_SIZE, TEST_SQUARE_SIZE };

    // Stroke inset by half the line width so the whole line stays inside the box.
    char content[128];
    double inset = TEST_SQUARE_LINE_WIDTH / 2.0;
    snprintf(content, sizeof(content), "1 0 0 RG %g w %g %g %g %g re S", TEST_SQUARE_LINE_WIDTH,
             inset, inset, TEST_SQUARE_SIZE - TEST_SQUARE_LINE_WIDTH,
             TEST_SQUARE_SIZE - TEST_SQUARE_LINE_WIDTH);

    PdfObject appearance = pdf_make_dictionary();
    appearance.type = PdfType::STREAM;
    pdf_dictionary_set(appearance, "Type", pdf_make_name("XObject"));
    pdf_dictionary_set(appearance, "Subtype", pdf_make_name("Form"));
    pdf_dictionary_set(appearance, "BBox", make_number_array(bounding_box, 4));
    std::string content_text = content;
    appearance.stream.assign(content_text.begin(), content_text.end());
    int appearance_number = pdf_update_add(update, appearance);

    PdfObject appearance_dictionary = pdf_make_dictionary();
    pdf_dictionary_set(appearance_dictionary, "N", pdf_make_reference(appearance_number, 0));

    PdfObject border = pdf_make_dictionary();
    pdf_dictionary_set(border, "W", pdf_make_real(TEST_SQUARE_LINE_WIDTH));

    PdfObject color = pdf_make_array();
    color.items.push_back(pdf_make_int(1));
    color.items.push_back(pdf_make_int(0));
    color.items.push_back(pdf_make_int(0));

    // /NM must be unique in the page; the new object number is.
    char name[64];
    snprintf(name, sizeof(name), "pdf-test-%d", update.next_number);

    PdfObject annotation = pdf_make_dictionary();
    pdf_dictionary_set(annotation, "Type", pdf_make_name("Annot"));
    pdf_dictionary_set(annotation, "Subtype", pdf_make_name("Square"));
    pdf_dictionary_set(annotation, "Rect", make_number_array(rect, 4));
    pdf_dictionary_set(annotation, "C", color);
    pdf_dictionary_set(annotation, "BS", border);
    pdf_dictionary_set(annotation, "T", pdf_make_string("pdf test"));
    pdf_dictionary_set(annotation, "Subj", pdf_make_string("Test"));
    pdf_dictionary_set(annotation, "Contents",
                       pdf_make_string("Test annotation from hanko-cli.exe annotate"));
    pdf_dictionary_set(annotation, "CreationDate", pdf_make_string(date));
    pdf_dictionary_set(annotation, "M", pdf_make_string(date));
    pdf_dictionary_set(annotation, "NM", pdf_make_string(name));
    pdf_dictionary_set(annotation, "F", pdf_make_int(ANNOTATION_FLAG_PRINT));
    pdf_dictionary_set(annotation, "P", pdf_make_reference(page.number, page.generation));
    pdf_dictionary_set(annotation, "AP", appearance_dictionary);
    int annotation_number = pdf_update_add(update, annotation);

    return link_annotation(document, page, annotation_number, update);
}

// Adds the annotation to the page's /Annots. The page always gets its own inline array: an
// indirect /Annots array may be shared by other pages, and changing it would add the
// annotation to them too. Returns false (and changes nothing) if the existing array can't be
// read, so existing annotations are never dropped.
static bool link_annotation(PdfDocument& document, const PdfPage& page, int annotation_number,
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
            log_error("page %d: /Annots is a %s, not an array; not changing it", page.number,
                      pdf_type_name(existing->type));
            return false;
        }
        array = *existing;
    }

    array.items.push_back(pdf_make_reference(annotation_number, 0));
    PdfObject updated_page = *page_object;
    pdf_dictionary_set(updated_page, "Annots", array);
    pdf_update_replace(update, page.number, page.generation, updated_page);
    return true;
}

static PdfObject make_number_array(const double* values, size_t count)
{
    PdfObject array = pdf_make_array();
    for (size_t i = 0; i < count; i++)
    {
        array.items.push_back(pdf_make_real(values[i]));
    }
    return array;
}

// A number of points, e.g. "12.5". Logs and returns false if text isn't one.
static bool parse_points(const std::string& text, double& out)
{
    char* end = nullptr;
    out = strtod(text.c_str(), &end);
    if (text.empty() || *end != '\0' || !std::isfinite(out))
    {
        log_error("not a number (points): %s", text.c_str());
        return false;
    }
    return true;
}
