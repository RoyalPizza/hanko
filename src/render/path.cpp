#include "render/path.hpp"

#include <cmath>

constexpr int MAX_CURVE_SEGMENTS = 256;
constexpr double TWO_THIRDS = 2.0 / 3.0;
constexpr double RECT_EPSILON = 1e-6;

static Point current_point(const Path& path);
static void flatten_cubic(Point p0, Point p1, Point p2, Point p3, double tolerance,
                          std::vector<Point>& out);

void path_clear(Path& path)
{
    path.verbs.clear();
    path.points.clear();
}

void path_move_to(Path& path, Point p)
{
    path.verbs.push_back(PathVerb::MOVE);
    path.points.push_back(p);
}

void path_line_to(Path& path, Point p)
{
    // §8.5.2.1: a segment without a current point starts a new subpath there.
    if (path.verbs.empty())
    {
        path_move_to(path, p);
        return;
    }
    path.verbs.push_back(PathVerb::LINE);
    path.points.push_back(p);
}

void path_cubic_to(Path& path, Point control1, Point control2, Point end)
{
    if (path.verbs.empty())
    {
        path_move_to(path, control1);
    }
    path.verbs.push_back(PathVerb::CUBIC);
    path.points.push_back(control1);
    path.points.push_back(control2);
    path.points.push_back(end);
}

void path_quad_to(Path& path, Point control, Point end)
{
    Point start = current_point(path);
    Point control1 = { start.x + TWO_THIRDS * (control.x - start.x),
                       start.y + TWO_THIRDS * (control.y - start.y) };
    Point control2 = { end.x + TWO_THIRDS * (control.x - end.x),
                       end.y + TWO_THIRDS * (control.y - end.y) };
    path_cubic_to(path, control1, control2, end);
}

void path_close(Path& path)
{
    if (!path.verbs.empty() && path.verbs.back() != PathVerb::CLOSE)
    {
        path.verbs.push_back(PathVerb::CLOSE);
    }
}

void path_rect(Path& path, double x, double y, double width, double height)
{
    path_move_to(path, { x, y });
    path_line_to(path, { x + width, y });
    path_line_to(path, { x + width, y + height });
    path_line_to(path, { x, y + height });
    path_close(path);
}

bool path_is_empty(const Path& path)
{
    for (PathVerb verb : path.verbs)
    {
        if (verb == PathVerb::LINE || verb == PathVerb::CUBIC)
        {
            return false;
        }
    }
    return true;
}

void path_flatten(const Path& path, const Matrix& m, double tolerance, std::vector<FlatPath>& out)
{
    out.clear();
    size_t point_index = 0;
    Point start = {};

    for (PathVerb verb : path.verbs)
    {
        switch (verb)
        {
            case PathVerb::MOVE:
                start = matrix_apply(m, path.points[point_index++]);
                out.push_back(FlatPath{});
                out.back().points.push_back(start);
                break;

            case PathVerb::LINE:
                out.back().points.push_back(matrix_apply(m, path.points[point_index++]));
                break;

            case PathVerb::CUBIC:
            {
                Point p0 = out.back().points.back();
                Point p1 = matrix_apply(m, path.points[point_index]);
                Point p2 = matrix_apply(m, path.points[point_index + 1]);
                Point p3 = matrix_apply(m, path.points[point_index + 2]);
                point_index += 3;
                flatten_cubic(p0, p1, p2, p3, tolerance, out.back().points);
                break;
            }

            case PathVerb::CLOSE:
                out.back().closed = true;
                // §8.5.2.1: after closing, the current point is the subpath's start; a
                // following segment begins a new subpath from there.
                out.push_back(FlatPath{});
                out.back().points.push_back(start);
                break;
        }
    }

    // Drop subpaths that are just a starting point.
    size_t kept = 0;
    for (size_t i = 0; i < out.size(); i++)
    {
        if (out[i].points.size() >= 2 || out[i].closed)
        {
            out[kept++] = out[i];
        }
    }
    out.resize(kept);
}

bool path_as_rect(const Path& path, const Matrix& m, double bounds[4])
{
    // m, then a 4-corner closed path, where every edge stays horizontal or vertical.
    bool axis_aligned = (std::fabs(m.b) < RECT_EPSILON && std::fabs(m.c) < RECT_EPSILON) ||
                        (std::fabs(m.a) < RECT_EPSILON && std::fabs(m.d) < RECT_EPSILON);
    if (!axis_aligned || path.points.size() != 4 || path.verbs.size() < 4)
    {
        return false;
    }

    if (path.verbs[0] != PathVerb::MOVE || path.verbs[1] != PathVerb::LINE ||
        path.verbs[2] != PathVerb::LINE || path.verbs[3] != PathVerb::LINE)
    {
        return false;
    }
    for (size_t i = 4; i < path.verbs.size(); i++)
    {
        if (path.verbs[i] != PathVerb::CLOSE)
        {
            return false;
        }
    }

    Point corners[4];
    for (int i = 0; i < 4; i++)
    {
        corners[i] = matrix_apply(m, path.points[(size_t)i]);
    }

    // Each edge, including the closing one, must be horizontal or vertical.
    for (int i = 0; i < 4; i++)
    {
        Point from = corners[i];
        Point to = corners[(i + 1) % 4];
        if (std::fabs(from.x - to.x) > RECT_EPSILON && std::fabs(from.y - to.y) > RECT_EPSILON)
        {
            return false;
        }
    }

    bounds[0] =
        std::fmin(std::fmin(corners[0].x, corners[1].x), std::fmin(corners[2].x, corners[3].x));
    bounds[1] =
        std::fmin(std::fmin(corners[0].y, corners[1].y), std::fmin(corners[2].y, corners[3].y));
    bounds[2] =
        std::fmax(std::fmax(corners[0].x, corners[1].x), std::fmax(corners[2].x, corners[3].x));
    bounds[3] =
        std::fmax(std::fmax(corners[0].y, corners[1].y), std::fmax(corners[2].y, corners[3].y));
    return true;
}

static Point current_point(const Path& path)
{
    if (path.points.empty())
    {
        return {};
    }
    return path.points.back();
}

// Splits the curve into equal parameter steps. The step count comes from how far the control
// points bend away from a straight line (the second differences bound the flattening error).
static void flatten_cubic(Point p0, Point p1, Point p2, Point p3, double tolerance,
                          std::vector<Point>& out)
{
    double ddx1 = p0.x - 2.0 * p1.x + p2.x;
    double ddy1 = p0.y - 2.0 * p1.y + p2.y;
    double ddx2 = p1.x - 2.0 * p2.x + p3.x;
    double ddy2 = p1.y - 2.0 * p2.y + p3.y;
    double bend =
        std::fmax(std::sqrt(ddx1 * ddx1 + ddy1 * ddy1), std::sqrt(ddx2 * ddx2 + ddy2 * ddy2));

    int segments = (int)std::ceil(std::sqrt(0.75 * bend / tolerance));
    if (segments < 1)
    {
        segments = 1;
    }
    if (segments > MAX_CURVE_SEGMENTS)
    {
        segments = MAX_CURVE_SEGMENTS;
    }

    for (int i = 1; i <= segments; i++)
    {
        double t = (double)i / segments;
        double u = 1.0 - t;
        double w0 = u * u * u;
        double w1 = 3.0 * u * u * t;
        double w2 = 3.0 * u * t * t;
        double w3 = t * t * t;
        out.push_back({ w0 * p0.x + w1 * p1.x + w2 * p2.x + w3 * p3.x,
                        w0 * p0.y + w1 * p1.y + w2 * p2.y + w3 * p3.y });
    }
}
