#include "font/font_truetype.hpp"

#include <cstring>

constexpr uint32_t TAG_TRUETYPE = 0x00010000;
constexpr uint32_t TAG_TRUE = 0x74727565; // 'true' (old Apple fonts)
constexpr int MAX_COMPOSITE_DEPTH = 8;
constexpr int MAX_POINTS = 65536;
// Glyphs (simple or composite) one outline may be built from. Components can repeat a glyph
// (or a composite that repeats another), so without a total the work grows exponentially
// with depth.
constexpr int MAX_GLYPH_PARTS = 1024;

// Simple glyph flags.
constexpr uint8_t FLAG_ON_CURVE = 0x01;
constexpr uint8_t FLAG_X_SHORT = 0x02;
constexpr uint8_t FLAG_Y_SHORT = 0x04;
constexpr uint8_t FLAG_REPEAT = 0x08;
constexpr uint8_t FLAG_X_SAME_OR_POSITIVE = 0x10;
constexpr uint8_t FLAG_Y_SAME_OR_POSITIVE = 0x20;

// Composite glyph flags.
constexpr uint16_t COMPONENT_ARGS_ARE_WORDS = 0x0001;
constexpr uint16_t COMPONENT_ARGS_ARE_XY = 0x0002;
constexpr uint16_t COMPONENT_HAS_SCALE = 0x0008;
constexpr uint16_t COMPONENT_MORE = 0x0020;
constexpr uint16_t COMPONENT_HAS_XY_SCALE = 0x0040;
constexpr uint16_t COMPONENT_HAS_2X2 = 0x0080;

struct GlyphPoint
{
    double x = 0.0;
    double y = 0.0;
    bool on_curve = false;
};

static bool in_range(const TrueTypeFont& font, uint32_t offset, uint32_t len);
static uint16_t read_u16(const TrueTypeFont& font, uint32_t offset);
static int16_t read_i16(const TrueTypeFont& font, uint32_t offset);
static uint32_t read_u32(const TrueTypeFont& font, uint32_t offset);
static double read_f2dot14(const TrueTypeFont& font, uint32_t offset);
static void read_cmap(TrueTypeFont& font, uint32_t cmap_offset, uint32_t cmap_len);
static bool glyph_location(const TrueTypeFont& font, int glyph, uint32_t& offset, uint32_t& len);
static bool simple_glyph(const TrueTypeFont& font, uint32_t offset, uint32_t len, int contours,
                         Path& out);
static bool composite_glyph(const TrueTypeFont& font, uint32_t offset, uint32_t len, int depth,
                            int& budget, Path& out);
static bool glyph_path(const TrueTypeFont& font, int glyph, int depth, int& budget, Path& out);
static void contour_to_path(const std::vector<GlyphPoint>& points, size_t first, size_t last,
                            Path& out);

bool truetype_load(const std::vector<uint8_t>& data, TrueTypeFont& font)
{
    font = TrueTypeFont{};
    font.data = data;
    if (!in_range(font, 0, 12))
    {
        return false;
    }

    uint32_t version = read_u32(font, 0);
    if (version != TAG_TRUETYPE && version != TAG_TRUE)
    {
        return false;
    }

    uint32_t cmap_offset = 0;
    uint32_t cmap_len = 0;
    uint32_t head_offset = 0;
    uint32_t hhea_offset = 0;
    uint32_t maxp_offset = 0;
    int table_count = read_u16(font, 4);
    for (int i = 0; i < table_count; i++)
    {
        uint32_t record = 12 + (uint32_t)i * 16;
        if (!in_range(font, record, 16))
        {
            return false;
        }
        uint32_t offset = read_u32(font, record + 8);
        uint32_t len = read_u32(font, record + 12);
        if (!in_range(font, offset, len))
        {
            continue;
        }

        char name[5] = {};
        memcpy(name, &font.data[record], 4);
        if (strcmp(name, "cmap") == 0)
        {
            cmap_offset = offset;
            cmap_len = len;
        }
        else if (strcmp(name, "glyf") == 0)
        {
            font.glyf_offset = offset;
            font.glyf_len = len;
        }
        else if (strcmp(name, "loca") == 0)
        {
            font.loca_offset = offset;
            font.loca_len = len;
        }
        else if (strcmp(name, "head") == 0 && len >= 54)
        {
            head_offset = offset;
        }
        else if (strcmp(name, "hhea") == 0 && len >= 36)
        {
            hhea_offset = offset;
        }
        else if (strcmp(name, "hmtx") == 0)
        {
            font.hmtx_offset = offset;
            font.hmtx_len = len;
        }
        else if (strcmp(name, "maxp") == 0 && len >= 6)
        {
            maxp_offset = offset;
        }
    }

    if (head_offset == 0 || font.glyf_offset == 0 || font.loca_offset == 0)
    {
        return false;
    }

    font.units_per_em = read_u16(font, head_offset + 18);
    if (font.units_per_em < 16)
    {
        font.units_per_em = 1000;
    }
    font.long_loca = read_i16(font, head_offset + 50) != 0;

    // loca has one more entry than there are glyphs.
    uint32_t loca_entry = font.long_loca ? 4 : 2;
    font.glyph_count = (int)(font.loca_len / loca_entry) - 1;
    if (maxp_offset != 0)
    {
        int maxp_glyphs = read_u16(font, maxp_offset + 4);
        if (maxp_glyphs < font.glyph_count)
        {
            font.glyph_count = maxp_glyphs;
        }
    }
    if (hhea_offset != 0)
    {
        font.metric_count = read_u16(font, hhea_offset + 34);
    }

    if (cmap_offset != 0)
    {
        read_cmap(font, cmap_offset, cmap_len);
    }
    return font.glyph_count > 0;
}

int truetype_lookup(const TrueTypeFont& font, uint32_t subtable, uint32_t code)
{
    if (subtable == 0 || !in_range(font, subtable, 4))
    {
        return 0;
    }

    uint16_t format = read_u16(font, subtable);
    switch (format)
    {
        case 0:
        {
            // 256 one-byte glyph indexes.
            if (code > 255 || !in_range(font, subtable + 6, 256))
            {
                return 0;
            }
            return font.data[subtable + 6 + code];
        }

        case 4:
        {
            // Segments of consecutive codes, each with a delta or an index into glyphIdArray.
            int segment_count = read_u16(font, subtable + 6) / 2;
            uint32_t ends = subtable + 14;
            uint32_t starts = ends + (uint32_t)segment_count * 2 + 2;
            uint32_t deltas = starts + (uint32_t)segment_count * 2;
            uint32_t range_offsets = deltas + (uint32_t)segment_count * 2;
            if (!in_range(font, ends, (uint32_t)segment_count * 8 + 2))
            {
                return 0;
            }
            for (int i = 0; i < segment_count; i++)
            {
                uint32_t end = read_u16(font, ends + (uint32_t)i * 2);
                if (code > end)
                {
                    continue;
                }
                uint32_t start = read_u16(font, starts + (uint32_t)i * 2);
                if (code < start)
                {
                    return 0;
                }
                uint16_t delta = read_u16(font, deltas + (uint32_t)i * 2);
                uint32_t range_position = range_offsets + (uint32_t)i * 2;
                uint16_t range_offset = read_u16(font, range_position);
                if (range_offset == 0)
                {
                    return (uint16_t)(code + delta);
                }
                uint32_t glyph_position = range_position + range_offset + (code - start) * 2;
                if (!in_range(font, glyph_position, 2))
                {
                    return 0;
                }
                uint16_t glyph = read_u16(font, glyph_position);
                return glyph == 0 ? 0 : (uint16_t)(glyph + delta);
            }
            return 0;
        }

        case 6:
        {
            // One range of codes.
            uint32_t first = read_u16(font, subtable + 6);
            uint32_t count = read_u16(font, subtable + 8);
            if (code < first || code >= first + count ||
                !in_range(font, subtable + 10 + (code - first) * 2, 2))
            {
                return 0;
            }
            return read_u16(font, subtable + 10 + (code - first) * 2);
        }

        case 12:
        {
            // Groups of 32-bit code ranges.
            if (!in_range(font, subtable, 16))
            {
                return 0;
            }
            uint32_t group_count = read_u32(font, subtable + 12);
            for (uint32_t i = 0; i < group_count; i++)
            {
                uint32_t group = subtable + 16 + i * 12;
                if (!in_range(font, group, 12))
                {
                    return 0;
                }
                uint32_t start = read_u32(font, group);
                uint32_t end = read_u32(font, group + 4);
                if (code >= start && code <= end)
                {
                    return (int)(read_u32(font, group + 8) + (code - start));
                }
            }
            return 0;
        }

        default:
            return 0;
    }
}

bool truetype_glyph_path(const TrueTypeFont& font, int glyph, Path& out)
{
    path_clear(out);
    int budget = MAX_GLYPH_PARTS;
    if (!glyph_path(font, glyph, 0, budget, out))
    {
        return false;
    }

    double scale = 1.0 / font.units_per_em;
    for (Point& p : out.points)
    {
        p.x *= scale;
        p.y *= scale;
    }
    return true;
}

double truetype_advance(const TrueTypeFont& font, int glyph)
{
    if (font.metric_count <= 0 || font.hmtx_offset == 0)
    {
        return 0.0;
    }

    // Glyphs past numberOfHMetrics share the last advance.
    int index = glyph < font.metric_count ? glyph : font.metric_count - 1;
    uint32_t offset = font.hmtx_offset + (uint32_t)index * 4;
    if (index < 0 || !in_range(font, offset, 2))
    {
        return 0.0;
    }
    return (double)read_u16(font, offset) / font.units_per_em;
}

static bool in_range(const TrueTypeFont& font, uint32_t offset, uint32_t len)
{
    return (uint64_t)offset + len <= font.data.size();
}

static uint16_t read_u16(const TrueTypeFont& font, uint32_t offset)
{
    if (!in_range(font, offset, 2))
    {
        return 0;
    }
    return (uint16_t)((font.data[offset] << 8) | font.data[offset + 1]);
}

static int16_t read_i16(const TrueTypeFont& font, uint32_t offset)
{
    return (int16_t)read_u16(font, offset);
}

static uint32_t read_u32(const TrueTypeFont& font, uint32_t offset)
{
    return ((uint32_t)read_u16(font, offset) << 16) | read_u16(font, offset + 2);
}

// 2.14 fixed point: used for composite glyph scales.
static double read_f2dot14(const TrueTypeFont& font, uint32_t offset)
{
    return read_i16(font, offset) / 16384.0;
}

static void read_cmap(TrueTypeFont& font, uint32_t cmap_offset, uint32_t cmap_len)
{
    int count = read_u16(font, cmap_offset + 2);
    for (int i = 0; i < count; i++)
    {
        uint32_t record = cmap_offset + 4 + (uint32_t)i * 8;
        if (record + 8 > cmap_offset + cmap_len)
        {
            return;
        }
        uint16_t platform = read_u16(font, record);
        uint16_t encoding = read_u16(font, record + 2);
        uint32_t subtable = cmap_offset + read_u32(font, record + 4);
        if (!in_range(font, subtable, 4))
        {
            continue;
        }

        if (platform == 3 && encoding == 0)
        {
            font.cmap_symbol = subtable;
        }
        else if ((platform == 3 && (encoding == 1 || encoding == 10)) || platform == 0)
        {
            // Prefer the full-repertoire (format 12) table when there are several.
            if (font.cmap_unicode == 0 || read_u16(font, subtable) == 12)
            {
                font.cmap_unicode = subtable;
            }
        }
        else if (platform == 1 && encoding == 0)
        {
            font.cmap_mac_roman = subtable;
        }
    }
}

static bool glyph_location(const TrueTypeFont& font, int glyph, uint32_t& offset, uint32_t& len)
{
    if (glyph < 0 || glyph >= font.glyph_count)
    {
        return false;
    }

    uint32_t start = 0;
    uint32_t end = 0;
    if (font.long_loca)
    {
        start = read_u32(font, font.loca_offset + (uint32_t)glyph * 4);
        end = read_u32(font, font.loca_offset + (uint32_t)glyph * 4 + 4);
    }
    else
    {
        start = (uint32_t)read_u16(font, font.loca_offset + (uint32_t)glyph * 2) * 2;
        end = (uint32_t)read_u16(font, font.loca_offset + (uint32_t)glyph * 2 + 2) * 2;
    }

    if (end < start || end > font.glyf_len)
    {
        return false;
    }
    offset = font.glyf_offset + start;
    len = end - start;
    return true;
}

static bool glyph_path(const TrueTypeFont& font, int glyph, int depth, int& budget, Path& out)
{
    if (--budget < 0)
    {
        return false;
    }

    uint32_t offset = 0;
    uint32_t len = 0;
    if (!glyph_location(font, glyph, offset, len))
    {
        return false;
    }
    if (len == 0)
    {
        return true; // no outline, e.g. space
    }
    if (len < 10)
    {
        return false;
    }

    int contours = read_i16(font, offset);
    if (contours >= 0)
    {
        return simple_glyph(font, offset, len, contours, out);
    }
    return composite_glyph(font, offset, len, depth, budget, out);
}

// Header (10 bytes), contour end points, instructions, flags, then x and y deltas.
static bool simple_glyph(const TrueTypeFont& font, uint32_t offset, uint32_t len, int contours,
                         Path& out)
{
    uint32_t end = offset + len;
    uint32_t position = offset + 10;
    if (contours == 0)
    {
        return true;
    }

    std::vector<int> contour_ends;
    for (int i = 0; i < contours; i++)
    {
        contour_ends.push_back(read_u16(font, position));
        position += 2;
    }
    int point_count = contour_ends.back() + 1;
    if (point_count <= 0 || point_count > MAX_POINTS)
    {
        return false;
    }

    uint16_t instruction_len = read_u16(font, position);
    position += 2 + instruction_len;

    std::vector<uint8_t> flags;
    while ((int)flags.size() < point_count)
    {
        if (position >= end)
        {
            return false;
        }
        uint8_t flag = font.data[position++];
        flags.push_back(flag);
        if ((flag & FLAG_REPEAT) != 0)
        {
            if (position >= end)
            {
                return false;
            }
            int repeat = font.data[position++];
            for (int r = 0; r < repeat && (int)flags.size() < point_count; r++)
            {
                flags.push_back(flag);
            }
        }
    }

    std::vector<GlyphPoint> points((size_t)point_count);
    int value = 0;
    for (int i = 0; i < point_count; i++)
    {
        uint8_t flag = flags[(size_t)i];
        if ((flag & FLAG_X_SHORT) != 0)
        {
            int delta = position < end ? font.data[position++] : 0;
            value += (flag & FLAG_X_SAME_OR_POSITIVE) != 0 ? delta : -delta;
        }
        else if ((flag & FLAG_X_SAME_OR_POSITIVE) == 0)
        {
            value += read_i16(font, position);
            position += 2;
        }
        points[(size_t)i].x = value;
        points[(size_t)i].on_curve = (flag & FLAG_ON_CURVE) != 0;
    }

    value = 0;
    for (int i = 0; i < point_count; i++)
    {
        uint8_t flag = flags[(size_t)i];
        if ((flag & FLAG_Y_SHORT) != 0)
        {
            int delta = position < end ? font.data[position++] : 0;
            value += (flag & FLAG_Y_SAME_OR_POSITIVE) != 0 ? delta : -delta;
        }
        else if ((flag & FLAG_Y_SAME_OR_POSITIVE) == 0)
        {
            value += read_i16(font, position);
            position += 2;
        }
        points[(size_t)i].y = value;
    }

    size_t first = 0;
    for (int contour_end : contour_ends)
    {
        size_t last = (size_t)contour_end;
        if (last >= points.size() || last < first)
        {
            return false;
        }
        contour_to_path(points, first, last, out);
        first = last + 1;
    }
    return true;
}

// A contour is a loop of on-curve points and quadratic control points. Two control points in a
// row have an implied on-curve point halfway between them.
static void contour_to_path(const std::vector<GlyphPoint>& points, size_t first, size_t last,
                            Path& out)
{
    size_t count = last - first + 1;
    if (count < 2)
    {
        return;
    }

    // Start on an on-curve point, or the midpoint of the first two control points.
    size_t start = first;
    Point start_point = {};
    bool found = false;
    for (size_t i = first; i <= last; i++)
    {
        if (points[i].on_curve)
        {
            start = i;
            start_point = { points[i].x, points[i].y };
            found = true;
            break;
        }
    }
    if (!found)
    {
        start_point = { (points[first].x + points[first + 1].x) / 2.0,
                        (points[first].y + points[first + 1].y) / 2.0 };
        start = first;
    }

    path_move_to(out, start_point);
    bool have_control = false;
    Point control = {};
    for (size_t step = 1; step <= count; step++)
    {
        size_t index = first + (start - first + step) % count;
        const GlyphPoint& p = points[index];
        Point here = { p.x, p.y };

        if (p.on_curve)
        {
            if (have_control)
            {
                path_quad_to(out, control, here);
                have_control = false;
            }
            else
            {
                path_line_to(out, here);
            }
            continue;
        }

        if (have_control)
        {
            Point middle = { (control.x + here.x) / 2.0, (control.y + here.y) / 2.0 };
            path_quad_to(out, control, middle);
        }
        control = here;
        have_control = true;
    }

    if (have_control)
    {
        path_quad_to(out, control, start_point);
    }
    path_close(out);
}

// A composite glyph places other glyphs with an offset and an optional 2x2 transform.
static bool composite_glyph(const TrueTypeFont& font, uint32_t offset, uint32_t len, int depth,
                            int& budget, Path& out)
{
    if (depth >= MAX_COMPOSITE_DEPTH)
    {
        return false;
    }

    uint32_t end = offset + len;
    uint32_t position = offset + 10;
    uint16_t flags = COMPONENT_MORE;
    while ((flags & COMPONENT_MORE) != 0)
    {
        if (position + 4 > end)
        {
            return false;
        }
        flags = read_u16(font, position);
        int component = read_u16(font, position + 2);
        position += 4;

        uint32_t arguments_len = (flags & COMPONENT_ARGS_ARE_WORDS) != 0 ? 4 : 2;
        uint32_t transform_len = 0;
        if ((flags & COMPONENT_HAS_SCALE) != 0)
        {
            transform_len = 2;
        }
        else if ((flags & COMPONENT_HAS_XY_SCALE) != 0)
        {
            transform_len = 4;
        }
        else if ((flags & COMPONENT_HAS_2X2) != 0)
        {
            transform_len = 8;
        }
        if (position + arguments_len + transform_len > end)
        {
            return false;
        }

        double dx = 0.0;
        double dy = 0.0;
        if ((flags & COMPONENT_ARGS_ARE_WORDS) != 0)
        {
            dx = read_i16(font, position);
            dy = read_i16(font, position + 2);
            position += 4;
        }
        else
        {
            dx = (int8_t)font.data[position];
            dy = (int8_t)font.data[position + 1];
            position += 2;
        }
        if ((flags & COMPONENT_ARGS_ARE_XY) == 0)
        {
            // Point-matched placement: rare; place without offset.
            dx = 0.0;
            dy = 0.0;
        }

        Matrix m;
        if ((flags & COMPONENT_HAS_SCALE) != 0)
        {
            m.a = read_f2dot14(font, position);
            m.d = m.a;
            position += 2;
        }
        else if ((flags & COMPONENT_HAS_XY_SCALE) != 0)
        {
            m.a = read_f2dot14(font, position);
            m.d = read_f2dot14(font, position + 2);
            position += 4;
        }
        else if ((flags & COMPONENT_HAS_2X2) != 0)
        {
            m.a = read_f2dot14(font, position);
            m.b = read_f2dot14(font, position + 2);
            m.c = read_f2dot14(font, position + 4);
            m.d = read_f2dot14(font, position + 6);
            position += 8;
        }
        m.e = dx;
        m.f = dy;

        Path part;
        if (!glyph_path(font, component, depth + 1, budget, part))
        {
            if (budget < 0)
            {
                return false;
            }
            continue;
        }
        if (out.points.size() + part.points.size() > (size_t)MAX_POINTS * 4)
        {
            return false;
        }
        size_t point_index = 0;
        for (PathVerb verb : part.verbs)
        {
            out.verbs.push_back(verb);
            int point_count = verb == PathVerb::CUBIC ? 3 : (verb == PathVerb::CLOSE ? 0 : 1);
            for (int i = 0; i < point_count; i++)
            {
                out.points.push_back(matrix_apply(m, part.points[point_index++]));
            }
        }
    }
    return true;
}
