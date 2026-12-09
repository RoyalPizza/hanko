#pragma once

#include "render/bitmap.hpp"
#include "render/path.hpp"

#include <cstdint>
#include <vector>

// Anti-aliased polygon filling into a Bitmap. Coverage is the exact area of each pixel
// covered by the shape.

enum class FillRule
{
    NONZERO,
    EVEN_ODD,
};

struct Color
{
    double r = 0.0; // 0..1
    double g = 0.0;
    double b = 0.0;
};

// Pixel rectangle, x1/y1 exclusive.
struct IntRect
{
    int x0 = 0;
    int y0 = 0;
    int x1 = 0;
    int y1 = 0;
};

// Where drawing may happen: a pixel rectangle, plus an optional per-pixel mask (0..255)
// covering mask_rect (row by row, mask_rect's width per row). Outside mask_rect the mask is 0.
struct Clip
{
    IntRect rect;
    const uint8_t* mask = nullptr;
    IntRect mask_rect;
};

// Fills the polygons (each implicitly closed) with color at the given opacity (0..1).
void raster_fill(Bitmap& bitmap, const std::vector<FlatPath>& polygons, FillRule rule, Color color,
                 double alpha, const Clip& clip);

// Draws an RGBA image (straight alpha, row 0 at the top) onto the unit square that m maps to
// device pixels: image space, ISO 32000-1 §8.9.4, where (0, 0) is the image's bottom-left
// corner. Each pixel takes the image sample under its centre; an image much bigger than the
// area it covers is first averaged down, so it doesn't sparkle. alpha is multiplied in.
void raster_image(Bitmap& bitmap, const uint8_t* pixels, int width, int height, const Matrix& m,
                  double alpha, const Clip& clip);

// Makes a new mask of the polygons' coverage intersected with clip, covering only rect: the part
// of clip.rect (and of the width x height bitmap) the polygons touch.
void raster_clip_mask(int width, int height, const std::vector<FlatPath>& polygons, FillRule rule,
                      const Clip& clip, std::vector<uint8_t>& mask, IntRect& rect);

// Intersection of two pixel rectangles (may be empty: x1 <= x0 or y1 <= y0).
IntRect rect_intersect(const IntRect& a, const IntRect& b);

bool rect_is_empty(const IntRect& r);
