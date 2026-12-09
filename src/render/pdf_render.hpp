#pragma once

#include "font/pdf_font.hpp"
#include "pdf/pdf_document.hpp"
#include "render/bitmap.hpp"
#include "render/geometry.hpp"
#include "render/raster.hpp"

#include <array>
#include <cstddef>
#include <unordered_map>
#include <vector>

// Draws PDF pages into bitmaps: content streams (ISO 32000-1 §8, §9), form XObjects and
// annotation appearances (§12.5.5).

// Things kept between renders of the same document, so fonts are only loaded once. Belongs
// to one PdfDocument; clear it when the document changes.
// An image decoded to 8-bit RGBA (straight alpha, row 0 at the top), ready to draw.
struct RenderImage
{
    int width = 0;
    int height = 0;
    std::vector<uint8_t> pixels;
    const PdfObject* resources = nullptr; // where a named colour space was found, if any
};

struct RenderCache
{
    FontFiles font_files;
    std::unordered_map<const PdfObject*, PdfFont> fonts;
    // Image XObjects by object (image masks aren't kept: they take the current fill colour).
    // An entry with no pixels is an image that couldn't be decoded.
    std::unordered_map<const PdfObject*, RenderImage> images;
    size_t image_bytes = 0; // pixels held in images; past a budget the cache starts again
};

// A visible annotation on a page. number is 0 for annotations written directly into /Annots
// (not as their own object); those can't be changed by number.
struct PdfAnnotation
{
    const PdfObject* object = nullptr;
    int number = 0;
    int generation = 0;
    std::array<double, 4> rect = {}; // /Rect, normalised
};

// The page's visible annotations with a /Rect, in /Annots order (later ones are drawn on top).
void pdf_page_annotations(PdfDocument& document, size_t page_index,
                          std::vector<PdfAnnotation>& out);

// Renders one annotation's appearance into a transparent bitmap covering its pixels at dpi.
// area is where those pixels are on the page (page pixels at dpi). Empty if there's nothing
// to draw.
void pdf_render_annotation(PdfDocument& document, RenderCache& cache, size_t page_index,
                           const PdfObject& annotation, double dpi, Bitmap& bitmap, IntRect& area);

// Page size in pixels at dpi, after /Rotate.
void pdf_render_page_size(const PdfPage& page, double dpi, int& width, int& height);

// Matrix from the page's user space to page pixels (origin top-left, y down) at dpi.
Matrix pdf_render_page_matrix(const PdfPage& page, double dpi);

// Renders the part of the page given by area (in page pixels) into bitmap, which is resized to
// the area. A white page, then the content, then the annotations if annotations is true.
void pdf_render_page(PdfDocument& document, RenderCache& cache, size_t page_index, double dpi,
                     const IntRect& area, bool annotations, Bitmap& bitmap);
