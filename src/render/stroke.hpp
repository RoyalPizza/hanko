#pragma once

#include "render/path.hpp"

#include <vector>

// Turns stroked lines into polygons to fill, ISO 32000-1 §8.4.3: line width, caps, joins,
// miter limit, dash pattern.

enum class LineCap
{
    BUTT,
    ROUND,
    SQUARE,
};

enum class LineJoin
{
    MITER,
    ROUND,
    BEVEL,
};

struct StrokeStyle
{
    double width = 1.0;
    LineCap cap = LineCap::BUTT;
    LineJoin join = LineJoin::MITER;
    double miter_limit = 10.0;
    std::vector<double> dashes; // on, off, on, off, ... (empty: solid)
    double dash_phase = 0.0;
};

// Polygons covering the stroke of every polyline, all wound the same way so a nonzero fill
// draws their union. tolerance is the largest allowed error for round parts.
void stroke_polylines(const std::vector<FlatPath>& lines, const StrokeStyle& style,
                      double tolerance, std::vector<FlatPath>& polygons);
