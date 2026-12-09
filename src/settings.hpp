#pragma once

#include "ini.hpp"

#include <ctime>
#include <string>

// The user's settings, in %APPDATA%\Hanko\hanko.ini.

struct Settings
{
    std::string author;                   // written as /T on every markup
    std::string date_format = "M-D-YYYY"; // tokens: YYYY YY MM M DD D
    std::string theme = "matsuri";        // the viewer's look, by its key (gui/theme.hpp)
    bool stamps_panel_collapsed = false;  // the stamps panel folded to a strip
};

// The settings file in the app's AppData folder.
std::string settings_path();

// Reads settings from path; missing values keep their defaults. The default author is the
// Windows user name.
void settings_load(const std::string& path, Settings& settings);

// Reads settings from an INI file; missing values keep what settings has.
void settings_from_ini(const IniFile& file, Settings& settings);

// The settings as an INI file.
void settings_to_ini(const Settings& settings, IniFile& file);

// Writes settings to path. Logs and returns false on failure.
bool settings_save(const std::string& path, const Settings& settings);

// when as a date in the settings' format, e.g. "12-8-2026" for M-D-YYYY.
std::string settings_format_date(const Settings& settings, time_t when);

// when as a 24-hour time, "HH:MM".
std::string settings_format_time(time_t when);
