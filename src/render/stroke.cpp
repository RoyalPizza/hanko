#include "render/stroke.hpp"

#include <cmath>

constexpr double PI = 3.14159265358979323846;
constexpr double MIN_SEGMENT_LENGTH = 1e-9;
constexpr int MIN_CIRCLE_SEGMENTS = 8;
constexpr int MAX_CIRCLE_SEGMENTS = 128;
constexpr int MAX_DASHES = 100000;

static void apply_dashes(const FlatPath& line, const StrokeStyle& style, int& dash_count,
                         std::vector<FlatPath>& pieces);
static void stroke_one(const FlatPath& line, const StrokeStyle& style, double tolerance,
                       std::vector<FlatPath>& polygons);
static void add_segment(Point from, Point to, double half_width, std::vector<FlatPath>& polygons);
static void add_join(Point corner, Point before, Point after, const StrokeStyle& style,
                     double tolerance, std::vector<FlatPath>& polygons);
static void add_cap(Point end, Point direction_from, const StrokeStyle& style, double tolerance,
                    std::vector<FlatPath>& polygons);
static void add_circle(Point center, double radius, double tolerance,
                       std::vector<FlatPath>& polygons);
static void add_polygon(std::vector<Point> points, std::vector<FlatPath>& polygons);
static Point normal(Point from, Point to, double length);
static double distance(Point a, Point b);

void stroke_polylines(const std::vector<FlatPath>& lines, const StrokeStyle& style,
                      double tolerance, std::vector<FlatPath>& polygons)
{
    polygons.clear();
    if (style.width <= 0.0)
    {
        return;
    }

    int dash_count = 0; // shared by all subpaths, so many subpaths can't multiply MAX_DASHES
    for (const FlatPath& line : lines)
    {
        if (dash_count >= MAX_DASHES)
        {
            break; // the budget is spent: the rest isn't drawn, rather than drawn solid
        }
        if (style.dashes.empty())
        {
            stroke_one(line, style, tolerance, polygons);
            continue;
        }

        std::vector<FlatPath> pieces;
        apply_dashes(line, style, dash_count, pieces);
        for (const FlatPath& piece : pieces)
        {
            stroke_one(piece, style, tolerance, polygons);
        }
    }
}

// §8.4.3.6: walk along the line, switching between drawn and skipped lengths. The pattern
// restarts at every subpath.
static void apply_dashes(const FlatPath& line, const StrokeStyle& style, int& dash_count,
                         std::vector<FlatPath>& pieces)
{
    // An odd-length array repeats to make on/off pairs: [3] means 3 on, 3 off.
    std::vector<double> dashes = style.dashes;
    if (dashes.size() % 2 == 1)
    {
        dashes.insert(dashes.end(), style.dashes.begin(), style.dashes.end());
    }

    double total = 0.0;
    for (double dash : dashes)
    {
        if (dash < 0.0)
        {
            return;
        }
        total += dash;
    }
    if (total <= 0.0)
    {
        pieces.push_back(line);
        return;
    }

    std::vector<Point> points = line.points;
    if (line.closed && !points.empty())
    {
        points.push_back(points.front());
    }

    // Find where the phase puts us in the pattern.
    size_t index = 0;
    double phase = std::fmod(style.dash_phase, total);
    if (phase < 0.0)
    {
        phase += total;
    }
    while (phase >= dashes[index])
    {
        phase -= dashes[index];
        index = (index + 1) % dashes.size();
    }
    double remaining = dashes[index] - phase;
    bool drawing = index % 2 == 0;

    FlatPath current;
    if (drawing && !points.empty())
    {
        current.points.push_back(points.front());
    }

    for (size_t i = 0; i + 1 < points.size(); i++)
    {
        if (dash_count >= MAX_DASHES)
        {
            return; // out of budget: the rest of the line is dropped, not drawn solid
        }
        Point from = points[i];
        Point to = points[i + 1];
        double length = distance(from, to);
        double done = 0.0;
        while (length - done > remaining && dash_count < MAX_DASHES)
        {
            done += remaining;
            double t = done / length;
            Point split = { from.x + (to.x - from.x) * t, from.y + (to.y - from.y) * t };
            if (drawing)
            {
                current.points.push_back(split);
                pieces.push_back(current);
                current.points.clear();
            }
            else
            {
                current.points.push_back(split);
            }
            drawing = !drawing;
            index = (index + 1) % dashes.size();
            remaining = dashes[index];
            dash_count++;
        }
        remaining -= length - done;
        if (drawing)
        {
            current.points.push_back(to);
        }
    }

    if (drawing && current.points.size() >= 2)
    {
        pieces.push_back(current);
    }
}

static void stroke_one(const FlatPath& line, const StrokeStyle& style, double tolerance,
                       std::vector<FlatPath>& polygons)
{
    // Drop repeated points: they have no direction.
    std::vector<Point> points;
    for (const Point& p : line.points)
    {
        if (points.empty() || distance(points.back(), p) > MIN_SEGMENT_LENGTH)
        {
            points.push_back(p);
        }
    }
    bool closed = line.closed;
    if (closed && points.size() > 2 &&
        distance(points.front(), points.back()) <= MIN_SEGMENT_LENGTH)
    {
        points.pop_back();
    }

    double half_width = style.width / 2.0;
    if (points.size() == 1)
    {
        // §8.5.3.2: a zero-length subpath draws a dot with round caps, a square with square
        // caps, nothing with butt caps.
        if (style.cap == LineCap::ROUND)
        {
            add_circle(points[0], half_width, tolerance, polygons);
        }
        else if (style.cap == LineCap::SQUARE)
        {
            Point p = points[0];
            add_polygon({ { p.x - half_width, p.y - half_width },
                          { p.x + half_width, p.y - half_width },
                          { p.x + half_width, p.y + half_width },
                          { p.x - half_width, p.y + half_width } },
                        polygons);
        }
        return;
    }
    if (points.size() < 2)
    {
        return;
    }

    size_t count = points.size();
    size_t segments = closed ? count : count - 1;
    for (size_t i = 0; i < segments; i++)
    {
        add_segment(points[i], points[(i + 1) % count], half_width, polygons);
    }

    // Joins at inner corners; a closed line also joins where it meets itself.
    for (size_t i = 1; i + 1 < count; i++)
    {
        add_join(points[i], points[i - 1], points[i + 1], style, tolerance, polygons);
    }
    if (closed && count > 2)
    {
        add_join(points[0], points[count - 1], points[1], style, tolerance, polygons);
        add_join(points[count - 1], points[count - 2], points[0], style, tolerance, polygons);
        return;
    }

    add_cap(points[0], points[1], style, tolerance, polygons);
    add_cap(points[count - 1], points[count - 2], style, tolerance, polygons);
}

static void add_segment(Point from, Point to, double half_width, std::vector<FlatPath>& polygons)
{
    Point n = normal(from, to, half_width);
    add_polygon({ { from.x + n.x, from.y + n.y },
                  { to.x + n.x, to.y + n.y },
                  { to.x - n.x, to.y - n.y },
                  { from.x - n.x, from.y - n.y } },
                polygons);
}

// The two segment rectangles leave a wedge-shaped gap on the outside of the corner; the join
// fills it (§8.4.3.4).
static void add_join(Point corner, Point before, Point after, const StrokeStyle& style,
                     double tolerance, std::vector<FlatPath>& polygons)
{
    double half_width = style.width / 2.0;
    if (style.join == LineJoin::ROUND)
    {
        add_circle(corner, half_width, tolerance, polygons);
        return;
    }

    Point n1 = normal(before, corner, half_width);
    Point n2 = normal(corner, after, half_width);
    double cross = (corner.x - before.x) * (after.y - corner.y) -
                   (corner.y - before.y) * (after.x - corner.x);
    if (std::fabs(cross) < MIN_SEGMENT_LENGTH)
    {
        return; // straight on: no gap
    }

    // The outer side is opposite to the turn.
    double side = cross > 0.0 ? -1.0 : 1.0;
    Point outer1 = { corner.x + n1.x * side, corner.y + n1.y * side };
    Point outer2 = { corner.x + n2.x * side, corner.y + n2.y * side };

    if (style.join == LineJoin::MITER)
    {
        // Miter length / width = 1 / sin(angle / 2); beyond the limit it becomes a bevel.
        double length1 = distance(before, corner);
        double length2 = distance(corner, after);
        double cos_angle = ((before.x - corner.x) * (after.x - corner.x) +
                            (before.y - corner.y) * (after.y - corner.y)) /
                           (length1 * length2);
        double sin_half = std::sqrt(std::fmax(0.0, (1.0 - cos_angle) / 2.0));
        if (sin_half > 0.0 && 1.0 / sin_half <= style.miter_limit)
        {
            // The tip is where the two outer edges meet.
            Point d1 = { corner.x - before.x, corner.y - before.y };
            Point d2 = { after.x - corner.x, after.y - corner.y };
            double denominator = d1.x * d2.y - d1.y * d2.x;
            double t = ((outer2.x - outer1.x) * d2.y - (outer2.y - outer1.y) * d2.x) / denominator;
            Point tip = { outer1.x + d1.x * t, outer1.y + d1.y * t };
            add_polygon({ corner, outer1, tip, outer2 }, polygons);
            return;
        }
    }

    add_polygon({ corner, outer1, outer2 }, polygons);
}

// §8.4.3.3: butt ends at the point, round adds a half circle, square extends by half the
// width.
static void add_cap(Point end, Point direction_from, const StrokeStyle& style, double tolerance,
                    std::vector<FlatPath>& polygons)
{
    double half_width = style.width / 2.0;
    if (style.cap == LineCap::ROUND)
    {
        add_circle(end, half_width, tolerance, polygons);
        return;
    }
    if (style.cap != LineCap::SQUARE)
    {
        return;
    }

    double length = distance(direction_from, end);
    Point along = { (end.x - direction_from.x) / length * half_width,
                    (end.y - direction_from.y) / length * half_width };
    Point n = normal(direction_from, end, half_width);
    add_polygon({ { end.x + n.x, end.y + n.y },
                  { end.x + n.x + along.x, end.y + n.y + along.y },
                  { end.x - n.x + along.x, end.y - n.y + along.y },
                  { end.x - n.x, end.y - n.y } },
                polygons);
}

static void add_circle(Point center, double radius, double tolerance,
                       std::vector<FlatPath>& polygons)
{
    // Enough segments that the chord stays within tolerance of the arc.
    int segments = MIN_CIRCLE_SEGMENTS;
    if (radius > tolerance)
    {
        double step = 2.0 * std::acos(1.0 - tolerance / radius);
        segments = (int)std::ceil(2.0 * PI / step);
    }
    if (segments < MIN_CIRCLE_SEGMENTS)
    {
        segments = MIN_CIRCLE_SEGMENTS;
    }
    if (segments > MAX_CIRCLE_SEGMENTS)
    {
        segments = MAX_CIRCLE_SEGMENTS;
    }

    std::vector<Point> points;
    for (int i = 0; i < segments; i++)
    {
        double angle = 2.0 * PI * i / segments;
        points.push_back(
            { center.x + radius * std::cos(angle), center.y + radius * std::sin(angle) });
    }
    add_polygon(points, polygons);
}

// Every polygon is stored with positive signed area, so overlapping pieces add up instead of
// cancelling under the nonzero rule.
static void add_polygon(std::vector<Point> points, std::vector<FlatPath>& polygons)
{
    double area = 0.0;
    for (size_t i = 0; i < points.size(); i++)
    {
        const Point& a = points[i];
        const Point& b = points[(i + 1) % points.size()];
        area += a.x * b.y - b.x * a.y;
    }
    if (area < 0.0)
    {
        std::vector<Point> reversed(points.rbegin(), points.rend());
        points = reversed;
    }

    FlatPath polygon;
    polygon.points = points;
    polygon.closed = true;
    polygons.push_back(polygon);
}

// Perpendicular to from→to, of the given length.
static Point normal(Point from, Point to, double length)
{
    double dx = to.x - from.x;
    double dy = to.y - from.y;
    double d = std::sqrt(dx * dx + dy * dy);
    if (d <= 0.0)
    {
        return { 0.0, 0.0 };
    }
    return { -dy / d * length, dx / d * length };
}

static double distance(Point a, Point b)
{
    double dx = b.x - a.x;
    double dy = b.y - a.y;
    return std::sqrt(dx * dx + dy * dy);
}
