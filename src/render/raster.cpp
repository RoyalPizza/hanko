#include "render/raster.hpp"

#include <algorithm>
#include <cmath>
#include <vector>

constexpr int BAND_ROWS = 256; // fills and clips are computed this many rows at a time
constexpr double FULL_COVERAGE = 1.0 - 1.0 / 512.0; // rounds to the colour itself

// Coverage of each pixel in the shape's bounding box. Each edge adds signed area to the
// cells it crosses; a running sum along a row turns that into the winding coverage.
struct Coverage
{
    IntRect rect;
    int width = 0;
    std::vector<float> cells; // (width + 2) per row
};

static bool compute_coverage(const std::vector<FlatPath>& polygons, const IntRect& limit,
                             FillRule rule, Coverage& coverage, std::vector<float>& row_values);
static void add_edge(Coverage& coverage, Point from, Point to);
static void add_piece(Coverage& coverage, int row, double xa, double xb, double dy);
static float coverage_from_winding(float winding, FillRule rule);
static double mask_value(const Clip& clip, int x, int y);
static void fill_band(Bitmap& bitmap, const Coverage& coverage, const std::vector<float>& values,
                      Color color, double alpha, const Clip& clip);
static bool shape_bounds(const std::vector<FlatPath>& polygons, const IntRect& limit,
                         IntRect& rect);
static void shrink_image(const uint8_t* pixels, int width, int height, int step_x, int step_y,
                         std::vector<uint8_t>& out, int& out_width, int& out_height);

void raster_fill(Bitmap& bitmap, const std::vector<FlatPath>& polygons, FillRule rule, Color color,
                 double alpha, const Clip& clip)
{
    // In bands of rows: the coverage buffers (8 bytes a pixel) then stay small even for a
    // page-sized shape at high zoom.
    IntRect limit = rect_intersect(clip.rect, IntRect{ 0, 0, bitmap.width, bitmap.height });
    if (alpha <= 0.0)
    {
        return;
    }
    Coverage coverage;
    std::vector<float> values;
    for (int band_y = limit.y0; band_y < limit.y1; band_y += BAND_ROWS)
    {
        IntRect band = limit;
        band.y0 = band_y;
        band.y1 = std::min(limit.y1, band_y + BAND_ROWS);
        if (compute_coverage(polygons, band, rule, coverage, values))
        {
            fill_band(bitmap, coverage, values, color, alpha, clip);
        }
    }
}

void raster_image(Bitmap& bitmap, const uint8_t* pixels, int width, int height, const Matrix& m,
                  double alpha, const Clip& clip)
{
    Matrix inverse;
    if (width <= 0 || height <= 0 || alpha <= 0.0 || !matrix_invert(m, inverse))
    {
        return;
    }

    // The device pixels the image covers, within the clip.
    Point corners[4] = { matrix_apply(m, { 0.0, 0.0 }), matrix_apply(m, { 1.0, 0.0 }),
                         matrix_apply(m, { 0.0, 1.0 }), matrix_apply(m, { 1.0, 1.0 }) };
    double min_x = corners[0].x;
    double min_y = corners[0].y;
    double max_x = corners[0].x;
    double max_y = corners[0].y;
    for (const Point& corner : corners)
    {
        min_x = std::fmin(min_x, corner.x);
        min_y = std::fmin(min_y, corner.y);
        max_x = std::fmax(max_x, corner.x);
        max_y = std::fmax(max_y, corner.y);
    }
    // Clamped on both sides before converting, so far-away corners can't overflow an int.
    double right = (double)bitmap.width + 1.0;
    double bottom = (double)bitmap.height + 1.0;
    IntRect area = { (int)std::floor(std::clamp(min_x, -1.0, right)),
                     (int)std::floor(std::clamp(min_y, -1.0, bottom)),
                     (int)std::ceil(std::clamp(max_x, -1.0, right)),
                     (int)std::ceil(std::clamp(max_y, -1.0, bottom)) };
    area = rect_intersect(area,
                          rect_intersect(clip.rect, IntRect{ 0, 0, bitmap.width, bitmap.height }));
    if (rect_is_empty(area))
    {
        return;
    }

    // Device pixels per image pixel along each image axis; below half, average blocks first.
    double across = std::sqrt(m.a * m.a + m.b * m.b) / width;
    double down = std::sqrt(m.c * m.c + m.d * m.d) / height;
    int step_x =
        across > 0.0 && across < 0.5 ? (int)std::fmin(std::floor(1.0 / across), (double)width) : 1;
    int step_y =
        down > 0.0 && down < 0.5 ? (int)std::fmin(std::floor(1.0 / down), (double)height) : 1;
    std::vector<uint8_t> shrunk;
    if (step_x > 1 || step_y > 1)
    {
        shrink_image(pixels, width, height, step_x, step_y, shrunk, width, height);
        pixels = shrunk.data();
    }

    for (int y = area.y0; y < area.y1; y++)
    {
        uint8_t* row = &bitmap.pixels[(size_t)y * (size_t)bitmap.width * 4];
        for (int x = area.x0; x < area.x1; x++)
        {
            Point image = matrix_apply(inverse, { x + 0.5, y + 0.5 });
            if (image.x < 0.0 || image.x >= 1.0 || image.y <= 0.0 || image.y > 1.0)
            {
                continue;
            }
            int column = std::min((int)(image.x * width), width - 1);
            int line = std::min((int)((1.0 - image.y) * height), height - 1);
            const uint8_t* source = &pixels[((size_t)line * (size_t)width + (size_t)column) * 4];
            double a = source[3] / 255.0 * alpha * mask_value(clip, x, y);
            if (a <= 0.0)
            {
                continue;
            }
            uint8_t* pixel = &row[(size_t)x * 4];
            double below = pixel[3] / 255.0;
            double result = a + below * (1.0 - a);
            for (int channel = 0; channel < 3; channel++)
            {
                double value = (source[channel] * a + pixel[channel] * below * (1.0 - a)) / result;
                pixel[channel] = (uint8_t)(value + 0.5);
            }
            pixel[3] = (uint8_t)(result * 255.0 + 0.5);
        }
    }
}

void raster_clip_mask(int width, int height, const std::vector<FlatPath>& polygons, FillRule rule,
                      const Clip& clip, std::vector<uint8_t>& mask, IntRect& rect)
{
    mask.clear();
    IntRect limit = rect_intersect(clip.rect, IntRect{ 0, 0, width, height });
    if (!shape_bounds(polygons, limit, rect))
    {
        rect = IntRect{};
        return;
    }

    int cover_width = rect.x1 - rect.x0;
    int cover_height = rect.y1 - rect.y0;
    mask.assign((size_t)cover_width * (size_t)cover_height, 0);
    Coverage coverage;
    std::vector<float> values;
    for (int band_y = rect.y0; band_y < rect.y1; band_y += BAND_ROWS)
    {
        IntRect band = rect;
        band.y0 = band_y;
        band.y1 = std::min(rect.y1, band_y + BAND_ROWS);
        if (!compute_coverage(polygons, band, rule, coverage, values))
        {
            continue;
        }
        int band_width = coverage.rect.x1 - coverage.rect.x0;
        for (int y = coverage.rect.y0; y < coverage.rect.y1; y++)
        {
            for (int x = coverage.rect.x0; x < coverage.rect.x1; x++)
            {
                double a = values[(size_t)(y - coverage.rect.y0) * (size_t)band_width +
                                  (size_t)(x - coverage.rect.x0)] *
                           mask_value(clip, x, y);
                mask[(size_t)(y - rect.y0) * (size_t)cover_width + (size_t)(x - rect.x0)] =
                    (uint8_t)(a * 255.0 + 0.5);
            }
        }
    }
}

IntRect rect_intersect(const IntRect& a, const IntRect& b)
{
    IntRect r;
    r.x0 = a.x0 > b.x0 ? a.x0 : b.x0;
    r.y0 = a.y0 > b.y0 ? a.y0 : b.y0;
    r.x1 = a.x1 < b.x1 ? a.x1 : b.x1;
    r.y1 = a.y1 < b.y1 ? a.y1 : b.y1;
    return r;
}

bool rect_is_empty(const IntRect& r)
{
    return r.x1 <= r.x0 || r.y1 <= r.y0;
}

// Fills row_values with coverage 0..1 for every pixel of coverage.rect, row by row. Returns
// false if the shape doesn't touch limit.
static bool compute_coverage(const std::vector<FlatPath>& polygons, const IntRect& limit,
                             FillRule rule, Coverage& coverage, std::vector<float>& row_values)
{
    if (!shape_bounds(polygons, limit, coverage.rect))
    {
        return false;
    }

    int width = coverage.rect.x1 - coverage.rect.x0;
    int height = coverage.rect.y1 - coverage.rect.y0;
    coverage.width = width;
    coverage.cells.assign((size_t)(width + 2) * (size_t)height, 0.0f);

    for (const FlatPath& polygon : polygons)
    {
        size_t count = polygon.points.size();
        for (size_t i = 0; i < count; i++)
        {
            // Fills always close their subpaths (§8.5.3.1).
            Point from = polygon.points[i];
            Point to = polygon.points[(i + 1) % count];
            add_edge(coverage, from, to);
        }
    }

    row_values.assign((size_t)width * (size_t)height, 0.0f);
    for (int y = 0; y < height; y++)
    {
        const float* cells = &coverage.cells[(size_t)y * (size_t)(width + 2)];
        float* out = &row_values[(size_t)y * (size_t)width];
        float winding = 0.0f;
        for (int x = 0; x < width; x++)
        {
            winding += cells[x];
            out[x] = coverage_from_winding(winding, rule);
        }
    }

    return true;
}

// Splits the edge at pixel rows; each row's piece goes to add_piece.
static void add_edge(Coverage& coverage, Point from, Point to)
{
    double x0 = from.x - coverage.rect.x0;
    double y0 = from.y - coverage.rect.y0;
    double x1 = to.x - coverage.rect.x0;
    double y1 = to.y - coverage.rect.y0;
    if (y0 == y1)
    {
        return;
    }

    double direction = 1.0;
    if (y0 > y1)
    {
        direction = -1.0;
        double t = x0;
        x0 = x1;
        x1 = t;
        t = y0;
        y0 = y1;
        y1 = t;
    }

    int height = coverage.rect.y1 - coverage.rect.y0;
    double top = std::fmax(y0, 0.0);
    double bottom = std::fmin(y1, (double)height);
    if (top >= bottom)
    {
        return;
    }

    double dx_dy = (x1 - x0) / (y1 - y0);
    int first_row = (int)std::floor(top);
    int last_row = (int)std::ceil(bottom) - 1;
    for (int row = first_row; row <= last_row; row++)
    {
        double ya = std::fmax(top, (double)row);
        double yb = std::fmin(bottom, (double)row + 1.0);
        if (yb <= ya)
        {
            continue;
        }
        double xa = x0 + (ya - y0) * dx_dy;
        double xb = x0 + (yb - y0) * dx_dy;
        add_piece(coverage, row, xa, xb, (yb - ya) * direction);
    }
}

// One edge piece inside a single row. It covers every cell to its right fully (by dy), and
// the cells it passes through partly: the part of each cell right of the piece.
static void add_piece(Coverage& coverage, int row, double xa, double xb, double dy)
{
    double width = (double)coverage.width;
    // Parts left of the area are drawn at its left edge: they still cover everything to the
    // right. Parts right of it cover nothing visible.
    xa = std::fmin(std::fmax(xa, 0.0), width);
    xb = std::fmin(std::fmax(xb, 0.0), width);
    if (xa > xb)
    {
        double t = xa;
        xa = xb;
        xb = t;
    }

    float* cells = &coverage.cells[(size_t)row * (size_t)(coverage.width + 2)];
    double span = xb - xa;
    int first_cell = (int)std::floor(xa);
    int last_cell = (int)std::floor(xb);
    if (last_cell > first_cell && (double)last_cell == xb)
    {
        last_cell--;
    }

    for (int cell = first_cell; cell <= last_cell; cell++)
    {
        double sa = std::fmax(xa, (double)cell);
        double sb = std::fmin(xb, (double)cell + 1.0);
        double part = span > 0.0 ? dy * (sb - sa) / span : dy;
        double middle = (sa + sb) * 0.5 - cell;
        cells[cell] += (float)(part * (1.0 - middle));
        cells[cell + 1] += (float)(part * middle);
    }
}

// 1 where there is no mask, else the mask's value (0 outside its area).
static double mask_value(const Clip& clip, int x, int y)
{
    if (clip.mask == nullptr)
    {
        return 1.0;
    }
    const IntRect& area = clip.mask_rect;
    if (x < area.x0 || x >= area.x1 || y < area.y0 || y >= area.y1)
    {
        return 0.0;
    }
    size_t index = (size_t)(y - area.y0) * (size_t)(area.x1 - area.x0) + (size_t)(x - area.x0);
    return clip.mask[index] / 255.0;
}

static float coverage_from_winding(float winding, FillRule rule)
{
    float magnitude = std::fabs(winding);
    if (rule == FillRule::NONZERO)
    {
        return magnitude > 1.0f ? 1.0f : magnitude;
    }

    // Even-odd: 0 outside, 1 inside, 0 again where two layers overlap.
    float wrapped = std::fmod(magnitude, 2.0f);
    return wrapped > 1.0f ? 2.0f - wrapped : wrapped;
}

// Averages step_x x step_y blocks of an RGBA image (colours weighted by alpha) into one pixel.
static void shrink_image(const uint8_t* pixels, int width, int height, int step_x, int step_y,
                         std::vector<uint8_t>& out, int& out_width, int& out_height)
{
    out_width = (width + step_x - 1) / step_x;
    out_height = (height + step_y - 1) / step_y;
    out.assign((size_t)out_width * (size_t)out_height * 4, 0);
    for (int y = 0; y < out_height; y++)
    {
        for (int x = 0; x < out_width; x++)
        {
            double sums[4] = {};
            int count = 0;
            for (int source_y = y * step_y; source_y < std::min(height, (y + 1) * step_y);
                 source_y++)
            {
                for (int source_x = x * step_x; source_x < std::min(width, (x + 1) * step_x);
                     source_x++)
                {
                    const uint8_t* pixel =
                        &pixels[((size_t)source_y * (size_t)width + (size_t)source_x) * 4];
                    double a = pixel[3];
                    sums[0] += pixel[0] * a;
                    sums[1] += pixel[1] * a;
                    sums[2] += pixel[2] * a;
                    sums[3] += a;
                    count++;
                }
            }
            uint8_t* target = &out[((size_t)y * (size_t)out_width + (size_t)x) * 4];
            if (count == 0 || sums[3] <= 0.0)
            {
                continue;
            }
            for (int channel = 0; channel < 3; channel++)
            {
                target[channel] = (uint8_t)(sums[channel] / sums[3] + 0.5);
            }
            target[3] = (uint8_t)(sums[3] / count + 0.5);
        }
    }
}

// The pixels the polygons' bounding box covers, within limit. False if none.
static bool shape_bounds(const std::vector<FlatPath>& polygons, const IntRect& limit,
                         IntRect& rect)
{
    double min_x = 1e300;
    double min_y = 1e300;
    double max_x = -1e300;
    double max_y = -1e300;
    for (const FlatPath& polygon : polygons)
    {
        for (const Point& p : polygon.points)
        {
            min_x = std::fmin(min_x, p.x);
            min_y = std::fmin(min_y, p.y);
            max_x = std::fmax(max_x, p.x);
            max_y = std::fmax(max_y, p.y);
        }
    }
    if (min_x > max_x)
    {
        return false;
    }

    IntRect bounds;
    bounds.x0 = (int)std::fmax(std::floor(min_x), -1e9);
    bounds.y0 = (int)std::fmax(std::floor(min_y), -1e9);
    bounds.x1 = (int)std::fmin(std::ceil(max_x) + 1, 1e9);
    bounds.y1 = (int)std::fmin(std::ceil(max_y) + 1, 1e9);
    rect = rect_intersect(bounds, limit);
    return !rect_is_empty(rect);
}

// Blends the colour into the bitmap by one band's coverage.
static void fill_band(Bitmap& bitmap, const Coverage& coverage, const std::vector<float>& values,
                      Color color, double alpha, const Clip& clip)
{
    double source[3] = { color.r * 255.0, color.g * 255.0, color.b * 255.0 };
    uint8_t solid[3] = { (uint8_t)(source[0] + 0.5), (uint8_t)(source[1] + 0.5),
                         (uint8_t)(source[2] + 0.5) };
    int width = coverage.rect.x1 - coverage.rect.x0;
    for (int y = coverage.rect.y0; y < coverage.rect.y1; y++)
    {
        const float* row = &values[(size_t)(y - coverage.rect.y0) * (size_t)width];
        uint8_t* pixels = &bitmap.pixels[((size_t)y * (size_t)bitmap.width) * 4];
        for (int i = 0; i < width; i++)
        {
            int x = coverage.rect.x0 + i;
            double a = row[i] * alpha;
            if (a <= 0.0)
            {
                continue;
            }
            if (clip.mask != nullptr)
            {
                a *= mask_value(clip, x, y);
                if (a <= 0.0)
                {
                    continue;
                }
            }

            // Fast paths for the common cases: fully covered (the colour replaces the pixel),
            // and an opaque pixel below (a plain blend, no division).
            uint8_t* pixel = &pixels[(size_t)x * 4];
            if (a >= FULL_COVERAGE)
            {
                pixel[0] = solid[0];
                pixel[1] = solid[1];
                pixel[2] = solid[2];
                pixel[3] = 255;
                continue;
            }
            if (pixel[3] == 255)
            {
                for (int channel = 0; channel < 3; channel++)
                {
                    pixel[channel] =
                        (uint8_t)(pixel[channel] + (source[channel] - pixel[channel]) * a + 0.5);
                }
                continue;
            }

            // "Source over" with straight alpha: on a transparent pixel (an annotation layer)
            // the alpha grows with the coverage.
            double below = pixel[3] / 255.0;
            double result = a + below * (1.0 - a);
            if (result <= 0.0)
            {
                continue;
            }
            for (int channel = 0; channel < 3; channel++)
            {
                double value = (source[channel] * a + pixel[channel] * below * (1.0 - a)) / result;
                pixel[channel] = (uint8_t)(value + 0.5);
            }
            pixel[3] = (uint8_t)(result * 255.0 + 0.5);
        }
    }
}
