#include "stamp/snapshot.hpp"

#include "compress/deflate.hpp"
#include "log.hpp"
#include "pdf/pdf_copy.hpp"
#include "pdf/pdf_serialize.hpp"
#include "render/pdf_render.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <string>

constexpr double DISPLAY_DPI = 72.0; // display points: one unit per point
constexpr const char* SNAPSHOT_FORM = "Snap";
constexpr int64_t MAX_DRAW_PIXELS = 64LL * 1024 * 1024;

static bool page_content(PdfDocument& document, const PdfObject& page_object,
                         std::vector<uint8_t>& out);
static PdfObject numbers(const double* values, size_t count);
static PdfObject compressed_stream(const std::string& content);
static PdfObject compressed_stream(const std::vector<uint8_t>& content);
static bool open_snapshot(const std::vector<uint8_t>& data, PdfDocument& document);
static void resample(const Bitmap& source, int width, int height, Bitmap& out);

bool snapshot_capture(PdfDocument& document, size_t page_index, double x, double y, double width,
                      double height, std::vector<uint8_t>& out)
{
    if (page_index >= document.pages.size() || !std::isfinite(x) || !std::isfinite(y) ||
        !std::isfinite(width) || !std::isfinite(height) || width <= 0.0 || height <= 0.0)
    {
        log_error("snapshot: no such page or an empty box");
        return false;
    }
    const PdfPage& page = document.pages[page_index];
    if (page.inserted)
    {
        log_error("snapshot: page %zu is a new blank page; there is nothing on it to copy",
                  page_index + 1);
        return false;
    }
    const PdfObject* page_object = pdf_document_get(document, page.number);
    std::vector<uint8_t> content;
    if (!page_content(document, *page_object, content))
    {
        return false;
    }

    // The snapshot's own space: the box, origin at its bottom-left, y up, in points. The
    // form's /Matrix takes the page's space there (§8.10.1), its /BBox is the box in the page's
    // space, which clips the content to it.
    Matrix to_display = pdf_render_page_matrix(page, DISPLAY_DPI);
    Matrix to_box = { 1.0, 0.0, 0.0, -1.0, -x, y + height };
    Matrix to_snapshot = matrix_multiply(to_display, to_box);
    Matrix to_page;
    if (!matrix_invert(to_display, to_page))
    {
        log_error("snapshot: page %zu has an empty page box", page_index + 1);
        return false;
    }
    Point corners[4] = {
        { x, y }, { x + width, y }, { x, y + height }, { x + width, y + height }
    };
    double box[4] = { 1e300, 1e300, -1e300, -1e300 };
    for (Point corner : corners)
    {
        Point p = matrix_apply(to_page, corner);
        box[0] = std::fmin(box[0], p.x);
        box[1] = std::fmin(box[1], p.y);
        box[2] = std::fmax(box[2], p.x);
        box[3] = std::fmax(box[3], p.y);
    }
    double matrix[6] = { to_snapshot.a, to_snapshot.b, to_snapshot.c,
                         to_snapshot.d, to_snapshot.e, to_snapshot.f };

    PdfUpdate file;
    pdf_update_init_new(file);
    PdfCopy copy;
    PdfObject form = compressed_stream(content);
    pdf_dictionary_set(form, "Type", pdf_make_name("XObject"));
    pdf_dictionary_set(form, "Subtype", pdf_make_name("Form"));
    pdf_dictionary_set(form, "BBox", numbers(box, 4));
    pdf_dictionary_set(form, "Matrix", numbers(matrix, 6));
    pdf_dictionary_set(form, "Resources", pdf_copy_object(document, page.resources, copy, file));
    int form_number = pdf_update_add(file, form);

    // The page: white, then the copied content. §7.7.2-7.7.3.
    char text[256];
    snprintf(text, sizeof(text), "q 1 1 1 rg 0 0 %.4f %.4f re f Q /%s Do", width, height,
             SNAPSHOT_FORM);
    int content_number = pdf_update_add(file, compressed_stream(std::string(text)));
    PdfObject forms = pdf_make_dictionary();
    pdf_dictionary_set(forms, SNAPSHOT_FORM, pdf_make_reference(form_number, 0));
    PdfObject resources = pdf_make_dictionary();
    pdf_dictionary_set(resources, "XObject", forms);

    int pages_number = pdf_update_add(file, pdf_make_null());
    size_t pages_index = file.objects.size() - 1;
    double media_box[4] = { 0.0, 0.0, width, height };
    PdfObject snapshot_page = pdf_make_dictionary();
    pdf_dictionary_set(snapshot_page, "Type", pdf_make_name("Page"));
    pdf_dictionary_set(snapshot_page, "Parent", pdf_make_reference(pages_number, 0));
    pdf_dictionary_set(snapshot_page, "MediaBox", numbers(media_box, 4));
    pdf_dictionary_set(snapshot_page, "Resources", resources);
    pdf_dictionary_set(snapshot_page, "Contents", pdf_make_reference(content_number, 0));
    int page_number = pdf_update_add(file, snapshot_page);

    PdfObject kids = pdf_make_array();
    kids.items.push_back(pdf_make_reference(page_number, 0));
    PdfObject pages = pdf_make_dictionary();
    pdf_dictionary_set(pages, "Type", pdf_make_name("Pages"));
    pdf_dictionary_set(pages, "Kids", kids);
    pdf_dictionary_set(pages, "Count", pdf_make_int(1));
    file.objects[pages_index].object = pages;

    PdfObject catalog = pdf_make_dictionary();
    pdf_dictionary_set(catalog, "Type", pdf_make_name("Catalog"));
    pdf_dictionary_set(catalog, "Pages", pdf_make_reference(pages_number, 0));
    int catalog_number = pdf_update_add(file, catalog);

    return pdf_write_new(file, catalog_number, out);
}

bool snapshot_size(const std::vector<uint8_t>& data, double& width, double& height)
{
    PdfDocument document;
    if (!open_snapshot(data, document))
    {
        return false;
    }
    const std::array<double, 4>& box = document.pages[0].media_box;
    width = box[2] - box[0];
    height = box[3] - box[1];
    return true;
}

bool snapshot_to_form(const std::vector<uint8_t>& data, PdfUpdate& update, PdfObject& form)
{
    PdfDocument document;
    std::vector<uint8_t> content;
    if (!open_snapshot(data, document) ||
        !page_content(document, *pdf_document_get(document, document.pages[0].number), content))
    {
        return false;
    }
    const PdfPage& page = document.pages[0];
    double box[4] = { 0.0, 0.0, page.media_box[2] - page.media_box[0],
                      page.media_box[3] - page.media_box[1] };

    PdfCopy copy;
    form = compressed_stream(content);
    pdf_dictionary_set(form, "Type", pdf_make_name("XObject"));
    pdf_dictionary_set(form, "Subtype", pdf_make_name("Form"));
    pdf_dictionary_set(form, "BBox", numbers(box, 4));
    pdf_dictionary_set(form, "Resources", pdf_copy_object(document, page.resources, copy, update));
    return true;
}

bool snapshot_draw(const std::vector<uint8_t>& data, int width, int height, Bitmap& bitmap)
{
    PdfDocument document;
    if (width <= 0 || height <= 0 || (int64_t)width * height > MAX_DRAW_PIXELS ||
        !open_snapshot(data, document))
    {
        return false;
    }

    // Rendered at the resolution of the larger stretch, then fitted to the exact size.
    const std::array<double, 4>& box = document.pages[0].media_box;
    double page_width = box[2] - box[0];
    double page_height = box[3] - box[1];
    double dpi = DISPLAY_DPI * std::fmax(width / page_width, height / page_height);
    int render_width = 0;
    int render_height = 0;
    pdf_render_page_size(document.pages[0], dpi, render_width, render_height);
    if ((int64_t)render_width * render_height > MAX_DRAW_PIXELS)
    {
        return false;
    }
    RenderCache cache;
    Bitmap rendered;
    pdf_render_page(document, cache, 0, dpi, IntRect{ 0, 0, render_width, render_height }, false,
                    rendered);
    resample(rendered, width, height, bitmap);
    return true;
}

// The page's content streams decoded and joined, §7.8.2: one content stream or an array of
// them, read as if they were one.
static bool page_content(PdfDocument& document, const PdfObject& page_object,
                         std::vector<uint8_t>& out)
{
    out.clear();
    const PdfObject* contents = pdf_dictionary_get_resolved(document, page_object, "Contents");
    std::vector<const PdfObject*> streams;
    if (contents->type == PdfType::STREAM)
    {
        streams.push_back(contents);
    }
    else if (contents->type == PdfType::ARRAY)
    {
        for (const PdfObject& item : contents->items)
        {
            streams.push_back(pdf_resolve(document, &item));
        }
    }
    for (const PdfObject* stream : streams)
    {
        std::vector<uint8_t> decoded;
        if (stream->type != PdfType::STREAM ||
            !pdf_document_decode_stream(document, *stream, decoded))
        {
            log_error("snapshot: the page's content can't be read");
            return false;
        }
        out.insert(out.end(), decoded.begin(), decoded.end());
        out.push_back('\n');
    }
    return true;
}

static PdfObject numbers(const double* values, size_t count)
{
    PdfObject array = pdf_make_array();
    for (size_t i = 0; i < count; i++)
    {
        array.items.push_back(pdf_make_real(values[i]));
    }
    return array;
}

static PdfObject compressed_stream(const std::string& content)
{
    return compressed_stream(std::vector<uint8_t>(content.begin(), content.end()));
}

static PdfObject compressed_stream(const std::vector<uint8_t>& content)
{
    PdfObject stream = pdf_make_dictionary();
    stream.type = PdfType::STREAM;
    deflate_zlib(content.data(), content.size(), stream.stream);
    pdf_dictionary_set(stream, "Filter", pdf_make_name("FlateDecode"));
    return stream;
}

static bool open_snapshot(const std::vector<uint8_t>& data, PdfDocument& document)
{
    document.data = data;
    if (!pdf_document_load(document) || document.pages.empty())
    {
        log_error("snapshot: not a snapshot file");
        return false;
    }
    const std::array<double, 4>& box = document.pages[0].media_box;
    return box[2] > box[0] && box[3] > box[1];
}

// Fits a bitmap to width x height, averaging the source pixels under each target pixel (or
// taking the nearest when enlarging).
static void resample(const Bitmap& source, int width, int height, Bitmap& out)
{
    bitmap_create_transparent(out, width, height);
    if (source.width <= 0 || source.height <= 0)
    {
        return;
    }
    double step_x = (double)source.width / width;
    double step_y = (double)source.height / height;
    for (int y = 0; y < height; y++)
    {
        int y0 = (int)(y * step_y);
        int y1 = std::max(y0 + 1, std::min(source.height, (int)((y + 1) * step_y)));
        for (int x = 0; x < width; x++)
        {
            int x0 = (int)(x * step_x);
            int x1 = std::max(x0 + 1, std::min(source.width, (int)((x + 1) * step_x)));
            uint32_t sums[4] = {};
            uint32_t count = 0;
            for (int source_y = y0; source_y < y1 && source_y < source.height; source_y++)
            {
                for (int source_x = x0; source_x < x1 && source_x < source.width; source_x++)
                {
                    const uint8_t* pixel =
                        &source
                             .pixels[((size_t)source_y * (size_t)source.width + (size_t)source_x) *
                                     4];
                    for (int channel = 0; channel < 4; channel++)
                    {
                        sums[channel] += pixel[channel];
                    }
                    count++;
                }
            }
            uint8_t* target = &out.pixels[((size_t)y * (size_t)width + (size_t)x) * 4];
            for (int channel = 0; channel < 4 && count > 0; channel++)
            {
                target[channel] = (uint8_t)(sums[channel] / count);
            }
        }
    }
}
