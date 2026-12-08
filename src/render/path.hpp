#pragma once

#include "render/geometry.hpp"

#include <vector>

// A vector path (ISO 32000-1 §8.5.2): subpaths of lines and cubic Bézier curves.

enum class PathVerb
{
    MOVE,  // 1 point
    LINE,  // 1 point
    CUBIC, // 3 points: two control points, end point
    CLOSE, // 0 points
};

struct Path
{
    std::vector<PathVerb> verbs;
    std::vector<Point> points;
};

// A flattened subpath: straight segments only, in device space.
struct Polyline
{
    std::vector<Point> points;
    bool closed = false;
};

void path_clear(Path& path);
void path_move_to(Path& path, Point p);
void path_line_to(Path& path, Point p);
void path_cubic_to(Path& path, Point control1, Point control2, Point end);

// Quadratic curve, stored as the equivalent cubic (TrueType outlines use these).
void path_quad_to(Path& path, Point control, Point end);
void path_close(Path& path);

// Adds a closed rectangle subpath (the "re" operator).
void path_rect(Path& path, double x, double y, double width, double height);

// True if the path has no drawing segments.
bool path_is_empty(const Path& path);

// Transforms the path by m and turns curves into straight segments no further than tolerance
// (in transformed units) from the true curve.
void path_flatten(const Path& path, const Matrix& m, double tolerance, std::vector<Polyline>& out);

// If the path is a single axis-aligned rectangle after transforming by m, returns true and its
// bounds as x0 y0 x1 y1.
bool path_as_rect(const Path& path, const Matrix& m, double bounds[4]);
