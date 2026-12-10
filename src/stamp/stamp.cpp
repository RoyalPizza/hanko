#include "stamp/stamp.hpp"

#include "file.hpp"
#include "log.hpp"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <ctime>

constexpr const char* STAMPS_FILE_NAME = "stamps.ini";
constexpr const char* STAMP_SECTION = "stamp";
constexpr const char* MARKUP_SECTION = "markup";
constexpr const char* SNAPSHOTS_FOLDER = "snapshots\\";
// An export file starts with this section, so it is recognised.
constexpr const char* EXPORT_SECTION = "hanko";
constexpr const char* EXPORT_CONTENT = "stamps";
constexpr const char* EXPORT_VERSION = "1";
constexpr int MAX_UNIQUE_NAME_TRIES = 1000;
constexpr char HEX_DIGITS[] = "0123456789ABCDEF";
constexpr int MAX_SNAPSHOT_NAME_TRIES = 1000;
// The sample's markup blue (#0255D6).
constexpr Color DEFAULT_COLOR = { 2.0 / 255.0, 85.0 / 255.0, 214.0 / 255.0 };
constexpr double CHECK_SIZE = 14.0;
constexpr double CHECK_LINE_WIDTH = 1.5;

static void group_bounds(const std::vector<Markup>& markups, double& min_x, double& min_y,
                         double& max_x, double& max_y);
static void composite(Bitmap& target, const Bitmap& source, int x, int y);
static std::string kind_name(MarkupKind kind);
static MarkupKind kind_from_name(const std::string& name);
static std::string color_to_hex(Color color);
static Color color_from_hex(const std::string& text, Color fallback);
static std::string format_number(double value);
static std::string replace_all(std::string text, const std::string& from, const std::string& to);
static std::string snapshots_folder(const std::string& stamps_file);
static bool new_snapshot_name(const std::string& folder, std::string& name);
static void write_stamps(const std::vector<Stamp>& stamps, bool embed_snapshots, IniFile& file);
static std::string hex_from_bytes(const std::vector<uint8_t>& bytes);
static bool bytes_from_hex(const std::string& text, std::vector<uint8_t>& bytes);
static int hex_value(char c);

std::string stamps_path()
{
    return file_app_data_folder() + STAMPS_FILE_NAME;
}

void stamps_default(std::vector<Stamp>& stamps)
{
    stamps.clear();

    Markup check;
    check.kind = MarkupKind::INK;
    check.color = DEFAULT_COLOR;
    check.line_width = CHECK_LINE_WIDTH;
    check.strokes.push_back({ { 0.05 * CHECK_SIZE, 0.55 * CHECK_SIZE },
                              { 0.3 * CHECK_SIZE, 0.9 * CHECK_SIZE },
                              { 0.8 * CHECK_SIZE, 0.05 * CHECK_SIZE } });
    markup_fit_strokes(check);
    check.x = 0.0;
    check.y = 0.0;
    Stamp check_stamp;
    check_stamp.name = "Check mark";
    check_stamp.markups.push_back(check);
    stamps.push_back(check_stamp);
}

bool stamps_from_ini(const IniFile& file, std::vector<Stamp>& stamps)
{
    stamps.clear();
    for (size_t section = 0; section < file.sections.size(); section++)
    {
        int index = (int)section;
        if (file.sections[section] == STAMP_SECTION)
        {
            Stamp stamp;
            stamp.name = ini_get(file, index, "name", "Stamp");
            stamp.author = ini_get(file, index, "author", "");
            stamps.push_back(stamp);
            continue;
        }
        if (file.sections[section] != MARKUP_SECTION || stamps.empty())
        {
            continue;
        }

        // A [markup] belongs to the [stamp] before it.
        Markup markup;
        markup.kind = kind_from_name(ini_get(file, index, "kind", "text"));
        markup.x = atof(ini_get(file, index, "x", "0").c_str());
        markup.y = atof(ini_get(file, index, "y", "0").c_str());
        markup.width = atof(ini_get(file, index, "width", "0").c_str());
        markup.height = atof(ini_get(file, index, "height", "0").c_str());
        markup.text = ini_get(file, index, "text", "");
        markup.snapshot_file = ini_get(file, index, "file", "");
        // An export file carries the snapshot itself; it gets a file of its own when saved.
        std::string data = ini_get(file, index, "data", "");
        if (markup.kind == MarkupKind::SNAPSHOT && !data.empty())
        {
            if (!bytes_from_hex(data, markup.snapshot))
            {
                log_warning("stamp \"%s\": its snapshot data is damaged",
                            stamps.back().name.c_str());
                markup.snapshot.clear();
            }
            markup.snapshot_file.clear();
        }
        markup.font_size = atof(ini_get(file, index, "size", "10").c_str());
        markup.line_width = atof(ini_get(file, index, "line_width", "1.5").c_str());
        markup.color = color_from_hex(ini_get(file, index, "color", ""), DEFAULT_COLOR);
        if (markup.font_size <= 0.0)
        {
            markup.font_size = 10.0;
        }
        if (markup.line_width <= 0.0)
        {
            markup.line_width = 1.5;
        }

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
            if (!stroke.empty())
            {
                markup.strokes.push_back(stroke);
            }
        }
        stamps.back().markups.push_back(markup);
    }
    return !stamps.empty();
}

void stamps_to_ini(const std::vector<Stamp>& stamps, IniFile& file)
{
    file = IniFile{};
    write_stamps(stamps, false, file);
}

bool stamps_load(const std::string& path, std::vector<Stamp>& stamps)
{
    stamps.clear();
    IniFile file;
    if (!ini_load(path, file) || !stamps_from_ini(file, stamps))
    {
        return false;
    }

    // Snapshots are read from their files. One that can't be read keeps its file name (so
    // saving keeps the reference) but has no data, and placing leaves it out.
    std::string folder = snapshots_folder(path);
    for (Stamp& stamp : stamps)
    {
        for (Markup& markup : stamp.markups)
        {
            if (markup.kind != MarkupKind::SNAPSHOT)
            {
                continue;
            }
            bool plain_name = !markup.snapshot_file.empty() &&
                              markup.snapshot_file.find_first_of("\\/:") == std::string::npos;
            if (!plain_name || !file_read_all(folder + markup.snapshot_file, markup.snapshot))
            {
                log_warning("stamp \"%s\": its snapshot %s can't be read", stamp.name.c_str(),
                            markup.snapshot_file.c_str());
                markup.snapshot.clear();
            }
        }
    }
    return true;
}

bool stamps_save(const std::string& path, std::vector<Stamp>& stamps)
{
    // New snapshots get a file of their own next to the stamps file first.
    std::string folder = snapshots_folder(path);
    for (Stamp& stamp : stamps)
    {
        for (Markup& markup : stamp.markups)
        {
            if (markup.kind != MarkupKind::SNAPSHOT || !markup.snapshot_file.empty() ||
                markup.snapshot.empty())
            {
                continue;
            }
            if (!file_make_folder(folder) || !new_snapshot_name(folder, markup.snapshot_file) ||
                !file_write_all(folder + markup.snapshot_file, markup.snapshot))
            {
                log_error("can't save the snapshot of stamp \"%s\"", stamp.name.c_str());
                markup.snapshot_file.clear();
                return false;
            }
        }
    }

    IniFile file;
    stamps_to_ini(stamps, file);
    return ini_save(path, file);
}

int stamps_find(const std::vector<Stamp>& stamps, const std::string& name)
{
    for (size_t i = 0; i < stamps.size(); i++)
    {
        if (stamps[i].name == name)
        {
            return (int)i;
        }
    }
    return -1;
}

size_t stamps_put(std::vector<Stamp>& stamps, const Stamp& stamp)
{
    int index = stamps_find(stamps, stamp.name);
    if (index >= 0)
    {
        // New content; the stamp's own author stays unless the new one has one.
        std::string author = stamps[(size_t)index].author;
        stamps[(size_t)index] = stamp;
        if (stamp.author.empty())
        {
            stamps[(size_t)index].author = author;
        }
        return (size_t)index;
    }
    stamps.push_back(stamp);
    return stamps.size() - 1;
}

void stamps_to_export_ini(const std::vector<Stamp>& stamps, IniFile& file)
{
    file = IniFile{};
    int header = ini_add_section(file, EXPORT_SECTION);
    ini_add(file, header, "content", EXPORT_CONTENT);
    ini_add(file, header, "version", EXPORT_VERSION);
    write_stamps(stamps, true, file);
}

bool stamps_from_export_ini(const IniFile& file, std::vector<Stamp>& stamps)
{
    stamps.clear();
    if (file.sections.empty() || file.sections[0] != EXPORT_SECTION ||
        ini_get(file, 0, "content", "") != EXPORT_CONTENT)
    {
        log_error("this isn't a Hanko stamps file");
        return false;
    }
    if (!stamps_from_ini(file, stamps))
    {
        log_error("the file has no stamps");
        return false;
    }
    return true;
}

bool stamps_export(const std::string& path, const std::vector<Stamp>& stamps)
{
    IniFile file;
    stamps_to_export_ini(stamps, file);
    return ini_save(path, file);
}

bool stamps_import(const std::string& path, std::vector<Stamp>& stamps)
{
    stamps.clear();
    IniFile file;
    if (!ini_load(path, file))
    {
        log_error("can't read %s", path.c_str());
        return false;
    }
    return stamps_from_export_ini(file, stamps);
}

std::string stamps_unique_name(const std::vector<Stamp>& stamps, const std::string& name)
{
    if (stamps_find(stamps, name) < 0)
    {
        return name;
    }
    for (int n = 2; n < MAX_UNIQUE_NAME_TRIES; n++)
    {
        std::string candidate = name + " (" + std::to_string(n) + ")";
        if (stamps_find(stamps, candidate) < 0)
        {
            return candidate;
        }
    }
    return name;
}

std::string stamp_fill_text(const std::string& text, const Settings& settings, time_t when)
{
    std::string out = replace_all(text, "{date}", settings_format_date(settings, when));
    out = replace_all(out, "{time}", settings_format_time(when));
    return replace_all(out, "{author}", settings.author);
}

void stamp_place(const Stamp& stamp, const Settings& settings, time_t when, size_t page_index,
                 double x, double y, const PdfFont& font, std::vector<Markup>& out)
{
    out.clear();
    for (const Markup& source : stamp.markups)
    {
        // A snapshot whose file couldn't be read has nothing to place.
        if (source.kind == MarkupKind::SNAPSHOT && source.snapshot.empty())
        {
            continue;
        }
        Markup markup = source;
        markup.snapshot_file.clear(); // a placed copy isn't the stamp's file
        markup.page_index = page_index;
        markup.subject = stamp.name;
        markup.author = stamp.author.empty() ? settings.author : stamp.author;
        markup.created = when;
        markup.modified = when;
        if (markup.kind == MarkupKind::TEXT)
        {
            markup.text = stamp_fill_text(markup.text, settings, when);
            markup_fit_text(markup, font);
        }
        out.push_back(markup);
    }

    // Centred on the click.
    double min_x = 0.0;
    double min_y = 0.0;
    double max_x = 0.0;
    double max_y = 0.0;
    group_bounds(out, min_x, min_y, max_x, max_y);
    double shift_x = x - (min_x + max_x) / 2.0;
    double shift_y = y - (min_y + max_y) / 2.0;
    for (Markup& markup : out)
    {
        markup.x += shift_x;
        markup.y += shift_y;
    }
}

void stamp_from_markups(const std::string& name, const std::vector<Markup>& markups,
                        const Settings& settings, time_t when, Stamp& stamp)
{
    stamp = Stamp{};
    stamp.name = name;
    double min_x = 0.0;
    double min_y = 0.0;
    double max_x = 0.0;
    double max_y = 0.0;
    group_bounds(markups, min_x, min_y, max_x, max_y);
    std::string today = settings_format_date(settings, when);

    for (const Markup& source : markups)
    {
        Markup markup = source;
        markup.x -= min_x;
        markup.y -= min_y;
        markup.page_index = 0;
        markup.subject.clear();
        markup.author.clear();
        markup.created = 0;
        markup.modified = 0;
        if (markup.kind == MarkupKind::TEXT && !today.empty())
        {
            markup.text = replace_all(markup.text, today, "{date}");
        }
        stamp.markups.push_back(markup);
    }
}

bool stamp_from_strokes(const std::string& name, const std::vector<std::vector<Point>>& strokes,
                        Color color, double line_width, Stamp& stamp)
{
    stamp = Stamp{};
    stamp.name = name;
    Markup markup;
    markup.kind = MarkupKind::INK;
    markup.color = color;
    markup.line_width = line_width;
    for (const std::vector<Point>& stroke : strokes)
    {
        if (!stroke.empty())
        {
            markup.strokes.push_back(stroke);
        }
    }
    if (markup.strokes.empty())
    {
        return false;
    }

    // The box starts at the stamp's corner.
    markup_fit_strokes(markup);
    markup.x = 0.0;
    markup.y = 0.0;
    stamp.markups.push_back(markup);
    return true;
}

void stamp_size(const Stamp& stamp, const Settings& settings, const PdfFont& font, double& width,
                double& height)
{
    std::vector<Markup> placed;
    stamp_place(stamp, settings, time(nullptr), 0, 0.0, 0.0, font, placed);
    double min_x = 0.0;
    double min_y = 0.0;
    double max_x = 0.0;
    double max_y = 0.0;
    group_bounds(placed, min_x, min_y, max_x, max_y);
    width = max_x - min_x;
    height = max_y - min_y;
}

void stamp_draw(const Stamp& stamp, const Settings& settings, PdfFont& font,
                double pixels_per_point, Bitmap& bitmap)
{
    std::vector<Markup> placed;
    stamp_place(stamp, settings, time(nullptr), 0, 0.0, 0.0, font, placed);
    double min_x = 0.0;
    double min_y = 0.0;
    double max_x = 0.0;
    double max_y = 0.0;
    group_bounds(placed, min_x, min_y, max_x, max_y);
    for (Markup& markup : placed)
    {
        markup.x -= min_x;
        markup.y -= min_y;
    }

    int width = (int)std::ceil((max_x - min_x) * pixels_per_point) + 4;
    int height = (int)std::ceil((max_y - min_y) * pixels_per_point) + 4;
    bitmap_create_transparent(bitmap, width > 1 ? width : 1, height > 1 ? height : 1);
    for (const Markup& markup : placed)
    {
        Bitmap part;
        IntRect area;
        markup_draw(markup, font, pixels_per_point, part, area);
        composite(bitmap, part, area.x0 + 2, area.y0 + 2);
    }
}

static void group_bounds(const std::vector<Markup>& markups, double& min_x, double& min_y,
                         double& max_x, double& max_y)
{
    min_x = 1e300;
    min_y = 1e300;
    max_x = -1e300;
    max_y = -1e300;
    for (const Markup& markup : markups)
    {
        min_x = std::fmin(min_x, markup.x);
        min_y = std::fmin(min_y, markup.y);
        max_x = std::fmax(max_x, markup.x + markup.width);
        max_y = std::fmax(max_y, markup.y + markup.height);
    }
    if (min_x > max_x)
    {
        min_x = min_y = max_x = max_y = 0.0;
    }
}

// "Source over" of a transparent bitmap onto another at (x, y).
static void composite(Bitmap& target, const Bitmap& source, int x, int y)
{
    for (int row = 0; row < source.height; row++)
    {
        int target_y = y + row;
        if (target_y < 0 || target_y >= target.height)
        {
            continue;
        }
        for (int column = 0; column < source.width; column++)
        {
            int target_x = x + column;
            if (target_x < 0 || target_x >= target.width)
            {
                continue;
            }
            const uint8_t* from =
                &source.pixels[((size_t)row * (size_t)source.width + (size_t)column) * 4];
            uint8_t* to =
                &target.pixels[((size_t)target_y * (size_t)target.width + (size_t)target_x) * 4];
            double a = from[3] / 255.0;
            double below = to[3] / 255.0;
            double result = a + below * (1.0 - a);
            if (result <= 0.0)
            {
                continue;
            }
            for (int channel = 0; channel < 3; channel++)
            {
                to[channel] =
                    (uint8_t)((from[channel] * a + to[channel] * below * (1.0 - a)) / result +
                              0.5);
            }
            to[3] = (uint8_t)(result * 255.0 + 0.5);
        }
    }
}

static std::string kind_name(MarkupKind kind)
{
    switch (kind)
    {
        case MarkupKind::TEXT:
            return "text";
        case MarkupKind::INK:
            return "ink";
        case MarkupKind::LINE:
            return "line";
        case MarkupKind::SNAPSHOT:
            return "snapshot";
    }
    return "text";
}

static MarkupKind kind_from_name(const std::string& name)
{
    if (name == "ink")
    {
        return MarkupKind::INK;
    }
    if (name == "line")
    {
        return MarkupKind::LINE;
    }
    if (name == "snapshot")
    {
        return MarkupKind::SNAPSHOT;
    }
    return MarkupKind::TEXT;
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
    if (from.empty())
    {
        return text;
    }
    size_t position = 0;
    while ((position = text.find(from, position)) != std::string::npos)
    {
        text.replace(position, from.size(), to);
        position += to.size();
    }
    return text;
}

// The folder for snapshot files: "snapshots" next to the stamps file.
static std::string snapshots_folder(const std::string& stamps_file)
{
    size_t slash = stamps_file.find_last_of("\\/");
    std::string folder = slash == std::string::npos ? "" : stamps_file.substr(0, slash + 1);
    return folder + SNAPSHOTS_FOLDER;
}

// A file name not yet used in folder: snapshot-<time>-<n>.pdf.
static bool new_snapshot_name(const std::string& folder, std::string& name)
{
    long long now = (long long)time(nullptr);
    for (int attempt = 1; attempt <= MAX_SNAPSHOT_NAME_TRIES; attempt++)
    {
        char text[64];
        snprintf(text, sizeof(text), "snapshot-%lld-%d.pdf", now, attempt);
        if (!file_exists(folder + text))
        {
            name = text;
            return true;
        }
    }
    return false;
}

// The stamps as INI sections added to file; snapshots by file name, or with their data inside
// (embed_snapshots, for export files).
static void write_stamps(const std::vector<Stamp>& stamps, bool embed_snapshots, IniFile& file)
{
    for (const Stamp& stamp : stamps)
    {
        int section = ini_add_section(file, STAMP_SECTION);
        ini_add(file, section, "name", stamp.name);
        if (!stamp.author.empty())
        {
            ini_add(file, section, "author", stamp.author);
        }
        for (const Markup& markup : stamp.markups)
        {
            int item = ini_add_section(file, MARKUP_SECTION);
            ini_add(file, item, "kind", kind_name(markup.kind));
            ini_add(file, item, "x", format_number(markup.x));
            ini_add(file, item, "y", format_number(markup.y));
            ini_add(file, item, "width", format_number(markup.width));
            ini_add(file, item, "height", format_number(markup.height));
            ini_add(file, item, "color", color_to_hex(markup.color));
            if (markup.kind == MarkupKind::TEXT)
            {
                ini_add(file, item, "text", markup.text);
                ini_add(file, item, "size", format_number(markup.font_size));
                continue;
            }
            if (markup.kind == MarkupKind::SNAPSHOT)
            {
                if (embed_snapshots)
                {
                    ini_add(file, item, "data", hex_from_bytes(markup.snapshot));
                }
                else
                {
                    ini_add(file, item, "file", markup.snapshot_file);
                }
                continue;
            }
            ini_add(file, item, "line_width", format_number(markup.line_width));
            for (const std::vector<Point>& stroke : markup.strokes)
            {
                std::string line;
                for (const Point& p : stroke)
                {
                    line +=
                        (line.empty() ? "" : " ") + format_number(p.x) + " " + format_number(p.y);
                }
                ini_add(file, item, "stroke", line);
            }
        }
    }
}

static std::string hex_from_bytes(const std::vector<uint8_t>& bytes)
{
    static_assert(sizeof(HEX_DIGITS) == 17, "16 digits and the terminator");
    std::string text;
    text.reserve(bytes.size() * 2);
    for (uint8_t byte : bytes)
    {
        text += HEX_DIGITS[byte >> 4];
        text += HEX_DIGITS[byte & 0x0F];
    }
    return text;
}

// False if text isn't an even number of hex digits.
static bool bytes_from_hex(const std::string& text, std::vector<uint8_t>& bytes)
{
    bytes.clear();
    if (text.size() % 2 != 0)
    {
        return false;
    }
    bytes.reserve(text.size() / 2);
    for (size_t i = 0; i < text.size(); i += 2)
    {
        int high = hex_value(text[i]);
        int low = hex_value(text[i + 1]);
        if (high < 0 || low < 0)
        {
            bytes.clear();
            return false;
        }
        bytes.push_back((uint8_t)(high * 16 + low));
    }
    return true;
}

static int hex_value(char c)
{
    if (c >= '0' && c <= '9')
    {
        return c - '0';
    }
    if (c >= 'A' && c <= 'F')
    {
        return c - 'A' + 10;
    }
    if (c >= 'a' && c <= 'f')
    {
        return c - 'a' + 10;
    }
    return -1;
}
