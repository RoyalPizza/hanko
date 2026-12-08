#pragma once

#include "font/pdf_font.hpp"
#include "pdf/pdf_document.hpp"
#include "render/bitmap.hpp"
#include "render/geometry.hpp"
#include "render/raster.hpp"

#include <cstddef>
#include <unordered_map>

// Draws PDF pages into bitmaps: content streams (ISO 32000-1 §8, §9), form XObjects and
// annotation appearances (§12.5.5).

// Things kept between renders of the same document, so fonts are only loaded once. Belongs
// to one PdfDocument; clear it when the document changes.
struct RenderCache
{
    FontFiles font_files;
    std::unordered_map<const PdfObject*, PdfFont> fonts;
};

// Page size in pixels at dpi, after /Rotate.
void pdf_render_page_size(const PdfPage& page, double dpi, int& width, int& height);

// Matrix from the page's user space to page pixels (origin top-left, y down) at dpi.
Matrix pdf_render_page_matrix(const PdfPage& page, double dpi);

// Renders the part of the page given by area (in page pixels) into bitmap, which is resized to
// the area. A white page, then the content, then the annotations if annotations is true.
void pdf_render_page(PdfDocument& document, RenderCache& cache, size_t page_index, double dpi,
                     const IntRect& area, bool annotations, Bitmap& bitmap);
