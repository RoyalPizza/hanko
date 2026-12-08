#pragma once

#include "ini.hpp"
#include "render/geometry.hpp"
#include "render/raster.hpp"
#include "settings.hpp"

#include <ctime>
#include <string>
#include <vector>

// Stamp templates: what the user picks from to place a markup. Kept in
// %APPDATA%\Hanko\stamps.ini, one [stamp] section each.

enum class StampKind
{
    TEXT, // placed as a FreeText markup
    INK,  // placed as an Ink markup (initials, signatures, check marks)
};

struct StampTemplate
{
    std::string name;
    StampKind kind = StampKind::TEXT;
    std::string text;        // TEXT: may contain {date}, {time}, {author}
    bool ask = false;        // TEXT: ask for the text when placing
    double size = 10.0;      // TEXT: font size in points; INK: height in points
    Color color;             // 0..1
    double line_width = 1.5; // INK, in points
    // INK: strokes in units of the stamp height, x to the right, y down from the top.
    std::vector<std::vector<Point>> strokes;
};

// The templates file in the app's AppData folder.
std::string stamp_templates_path();

// The templates used when there is no file yet: Date, Text, Check mark.
void stamp_templates_default(std::vector<StampTemplate>& templates);

// Reads templates from path. Returns false if the file doesn't exist or has no templates.
bool stamp_templates_load(const std::string& path, std::vector<StampTemplate>& templates);

// Reads the [stamp] sections of an INI file. Returns false if there are none.
bool stamp_templates_from_ini(const IniFile& file, std::vector<StampTemplate>& templates);

// The templates as INI sections.
void stamp_templates_to_ini(const std::vector<StampTemplate>& templates, IniFile& file);

// Writes templates to path. Logs and returns false on failure.
bool stamp_templates_save(const std::string& path, const std::vector<StampTemplate>& templates);

// text with {date}, {time} and {author} filled in for the moment when.
std::string stamp_fill_text(const std::string& text, const Settings& settings, time_t when);

// Width of an ink template in units of its height (its strokes' right edge), at least 0.1.
double stamp_ink_width(const StampTemplate& stamp);
