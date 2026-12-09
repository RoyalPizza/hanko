#include "settings.hpp"

#include "file.hpp"
#include "ini.hpp"
#include "utf8.hpp"

#include <cstdio>
#include <cstdlib>

constexpr const char* SETTINGS_FILE_NAME = "hanko.ini";
constexpr const char* SECTION = "settings";
constexpr const char* PANEL_OPEN = "open";
constexpr const char* PANEL_COLLAPSED = "collapsed";

static std::string default_author();

std::string settings_path()
{
    return file_app_data_folder() + SETTINGS_FILE_NAME;
}

void settings_load(const std::string& path, Settings& settings)
{
    settings = Settings{};
    settings.author = default_author();

    IniFile file;
    if (ini_load(path, file))
    {
        settings_from_ini(file, settings);
    }
}

void settings_from_ini(const IniFile& file, Settings& settings)
{
    int section = -1;
    for (size_t i = 0; i < file.sections.size(); i++)
    {
        if (file.sections[i] == SECTION)
        {
            section = (int)i;
            break;
        }
    }
    settings.author = ini_get(file, section, "author", settings.author);
    settings.date_format = ini_get(file, section, "date_format", settings.date_format);
    settings.theme = ini_get(file, section, "theme", settings.theme);
    std::string panel = ini_get(file, section, "stamps_panel",
                                settings.stamps_panel_collapsed ? PANEL_COLLAPSED : PANEL_OPEN);
    settings.stamps_panel_collapsed = panel == PANEL_COLLAPSED;
}

void settings_to_ini(const Settings& settings, IniFile& file)
{
    int section = ini_add_section(file, SECTION);
    ini_add(file, section, "author", settings.author);
    ini_add(file, section, "date_format", settings.date_format);
    ini_add(file, section, "theme", settings.theme);
    ini_add(file, section, "stamps_panel",
            settings.stamps_panel_collapsed ? PANEL_COLLAPSED : PANEL_OPEN);
}

bool settings_save(const std::string& path, const Settings& settings)
{
    IniFile file;
    settings_to_ini(settings, file);
    return ini_save(path, file);
}

// Longest tokens first, so "YYYY" isn't read as two "YY" and "MM" not as two "M".
std::string settings_format_date(const Settings& settings, time_t when)
{
    struct tm local;
    if (localtime_s(&local, &when) != 0)
    {
        return "";
    }

    std::string out;
    const std::string& format = settings.date_format;
    char number[16];
    size_t i = 0;
    while (i < format.size())
    {
        if (format.compare(i, 4, "YYYY") == 0)
        {
            snprintf(number, sizeof(number), "%04d", local.tm_year + 1900);
            out += number;
            i += 4;
        }
        else if (format.compare(i, 2, "YY") == 0)
        {
            snprintf(number, sizeof(number), "%02d", (local.tm_year + 1900) % 100);
            out += number;
            i += 2;
        }
        else if (format.compare(i, 2, "MM") == 0)
        {
            snprintf(number, sizeof(number), "%02d", local.tm_mon + 1);
            out += number;
            i += 2;
        }
        else if (format[i] == 'M')
        {
            snprintf(number, sizeof(number), "%d", local.tm_mon + 1);
            out += number;
            i += 1;
        }
        else if (format.compare(i, 2, "DD") == 0)
        {
            snprintf(number, sizeof(number), "%02d", local.tm_mday);
            out += number;
            i += 2;
        }
        else if (format[i] == 'D')
        {
            snprintf(number, sizeof(number), "%d", local.tm_mday);
            out += number;
            i += 1;
        }
        else
        {
            out += format[i];
            i += 1;
        }
    }
    return out;
}

std::string settings_format_time(time_t when)
{
    struct tm local;
    if (localtime_s(&local, &when) != 0)
    {
        return "";
    }
    char text[16];
    snprintf(text, sizeof(text), "%02d:%02d", local.tm_hour, local.tm_min);
    return text;
}

// The Windows sign-in name, from the environment.
static std::string default_author()
{
    const wchar_t* name = _wgetenv(L"USERNAME");
    std::string author;
    if (name == nullptr || !utf8_from_wide(name, author))
    {
        return "";
    }
    return author;
}
