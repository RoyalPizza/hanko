#include "stamp/stamp_template.hpp"

#include "file.hpp"
#include "ini.hpp"

#include <cstdio>
#include <cstdlib>

constexpr const char* TEMPLATES_FILE_NAME = "stamps.ini";
constexpr const char* SECTION = "stamp";
constexpr double MIN_INK_WIDTH = 0.1;
// The sample's markup blue (#0255D6).
constexpr Color DEFAULT_COLOR = { 2.0 / 255.0, 85.0 / 255.0, 214.0 / 255.0 };

static std::string color_to_hex(Color color);
static Color color_from_hex(const std::string& text, Color fallback);
static std::string format_number(double value);
static std::string replace_all(std::string text, const std::string& from, const std::string& to);

std::string stamp_templates_path()
{
    return file_app_data_folder() + TEMPLATES_FILE_NAME;
}

void stamp_templates_default(std::vector<StampTemplate>& templates)
{
    templates.clear();

    StampTemplate date;
    date.name = "Date";
    date.kind = StampKind::TEXT;
    date.text = "{date}";
    date.size = 8.0;
    date.color = DEFAULT_COLOR;
    templates.push_back(date);

    StampTemplate text;
    text.name = "Text";
    text.kind = StampKind::TEXT;
    text.ask = true;
    text.size = 8.0;
    text.color = DEFAULT_COLOR;
    templates.push_back(text);

    StampTemplate check;
    check.name = "Check mark";
    check.kind = StampKind::INK;
    check.size = 14.0;
    check.color = DEFAULT_COLOR;
    check.line_width = 1.5;
    check.strokes.push_back({ { 0.05, 0.55 }, { 0.3, 0.9 }, { 0.8, 0.05 } });
    templates.push_back(check);
}

bool stamp_templates_load(const std::string& path, std::vector<StampTemplate>& templates)
{
    templates.clear();
    IniFile file;
    if (!ini_load(path, file))
    {
        return false;
    }
    return stamp_templates_from_ini(file, templates);
}

bool stamp_templates_from_ini(const IniFile& file, std::vector<StampTemplate>& templates)
{
    templates.clear();

    for (size_t section = 0; section < file.sections.size(); section++)
    {
        if (file.sections[section] != SECTION)
        {
            continue;
        }

        int index = (int)section;
        StampTemplate stamp;
        stamp.name = ini_get(file, index, "name", "Stamp");
        stamp.kind =
            ini_get(file, index, "kind", "text") == "ink" ? StampKind::INK : StampKind::TEXT;
        stamp.text = ini_get(file, index, "text", "");
        stamp.ask = ini_get(file, index, "ask", "no") == "yes";
        stamp.size = atof(ini_get(file, index, "size", "10").c_str());
        stamp.color = color_from_hex(ini_get(file, index, "color", ""), DEFAULT_COLOR);
        stamp.line_width = atof(ini_get(file, index, "width", "1.5").c_str());
        if (stamp.size <= 0.0)
        {
            stamp.size = 10.0;
        }
        if (stamp.line_width <= 0.0)
        {
            stamp.line_width = 1.5;
        }

        // Each "stroke" line is x y pairs.
        for (const IniEntry& entry : file.entries)
        {
            if (entry.section != index || entry.key != "stroke")
            {
                continue;
            }
            std::vector<Point> stroke;
            const char* cursor = entry.value.c_str();
            char* end = nullptr;
            while (true)
            {
                double x = strtod(cursor, &end);
                if (end == cursor)
                {
                    break;
                }
                cursor = end;
                double y = strtod(cursor, &end);
                if (end == cursor)
                {
                    break;
                }
                cursor = end;
                stroke.push_back({ x, y });
            }
            if (stroke.size() >= 1)
            {
                stamp.strokes.push_back(stroke);
            }
        }
        templates.push_back(stamp);
    }
    return !templates.empty();
}

bool stamp_templates_save(const std::string& path, const std::vector<StampTemplate>& templates)
{
    IniFile file;
    stamp_templates_to_ini(templates, file);
    return ini_save(path, file);
}

void stamp_templates_to_ini(const std::vector<StampTemplate>& templates, IniFile& file)
{
    file = IniFile{};
    for (const StampTemplate& stamp : templates)
    {
        int section = ini_add_section(file, SECTION);
        ini_add(file, section, "name", stamp.name);
        ini_add(file, section, "kind", stamp.kind == StampKind::INK ? "ink" : "text");
        if (stamp.kind == StampKind::TEXT)
        {
            ini_add(file, section, "text", stamp.text);
            ini_add(file, section, "ask", stamp.ask ? "yes" : "no");
        }
        ini_add(file, section, "size", format_number(stamp.size));
        ini_add(file, section, "color", color_to_hex(stamp.color));
        if (stamp.kind == StampKind::INK)
        {
            ini_add(file, section, "width", format_number(stamp.line_width));
            for (const std::vector<Point>& stroke : stamp.strokes)
            {
                std::string line;
                for (const Point& p : stroke)
                {
                    line +=
                        (line.empty() ? "" : " ") + format_number(p.x) + " " + format_number(p.y);
                }
                ini_add(file, section, "stroke", line);
            }
        }
    }
}

std::string stamp_fill_text(const std::string& text, const Settings& settings, time_t when)
{
    std::string out = replace_all(text, "{date}", settings_format_date(settings, when));
    out = replace_all(out, "{time}", settings_format_time(when));
    return replace_all(out, "{author}", settings.author);
}

double stamp_ink_width(const StampTemplate& stamp)
{
    double right = MIN_INK_WIDTH;
    for (const std::vector<Point>& stroke : stamp.strokes)
    {
        for (const Point& p : stroke)
        {
            right = p.x > right ? p.x : right;
        }
    }
    return right;
}

static std::string color_to_hex(Color color)
{
    char text[8];
    snprintf(text, sizeof(text), "%02X%02X%02X", (int)(color.r * 255.0 + 0.5),
             (int)(color.g * 255.0 + 0.5), (int)(color.b * 255.0 + 0.5));
    return text;
}

static Color color_from_hex(const std::string& text, Color fallback)
{
    if (text.size() != 6)
    {
        return fallback;
    }
    char* end = nullptr;
    unsigned long value = strtoul(text.c_str(), &end, 16);
    if (end != text.c_str() + 6)
    {
        return fallback;
    }
    return { ((value >> 16) & 0xFF) / 255.0, ((value >> 8) & 0xFF) / 255.0,
             (value & 0xFF) / 255.0 };
}

// Short decimal text: up to 4 decimals, trailing zeros dropped.
static std::string format_number(double value)
{
    char text[64];
    snprintf(text, sizeof(text), "%.4f", value);
    std::string out = text;
    while (!out.empty() && out.back() == '0')
    {
        out.pop_back();
    }
    if (!out.empty() && out.back() == '.')
    {
        out.pop_back();
    }
    return out == "-0" ? "0" : out;
}

static std::string replace_all(std::string text, const std::string& from, const std::string& to)
{
    size_t position = 0;
    while ((position = text.find(from, position)) != std::string::npos)
    {
        text.replace(position, from.size(), to);
        position += to.size();
    }
    return text;
}
