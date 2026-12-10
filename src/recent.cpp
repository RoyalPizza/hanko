#include "recent.hpp"

#include "file.hpp"
#include "ini.hpp"

constexpr const char* RECENT_FILE_NAME = "recent.ini";
constexpr const char* SECTION = "recent";
constexpr const char* KEY = "file";

static bool same_path(const std::string& a, const std::string& b);

std::string recent_path()
{
    return file_app_data_folder() + RECENT_FILE_NAME;
}

void recent_load(const std::string& path, std::vector<std::string>& files)
{
    files.clear();
    IniFile file;
    if (!ini_load(path, file))
    {
        return;
    }
    for (const IniEntry& entry : file.entries)
    {
        if (entry.section >= 0 && file.sections[(size_t)entry.section] == SECTION &&
            entry.key == KEY && !entry.value.empty() && files.size() < MAX_RECENT_FILES)
        {
            files.push_back(entry.value);
        }
    }
}

bool recent_save(const std::string& path, const std::vector<std::string>& files)
{
    IniFile file;
    int section = ini_add_section(file, SECTION);
    for (const std::string& name : files)
    {
        ini_add(file, section, KEY, name);
    }
    return ini_save(path, file);
}

void recent_add(std::vector<std::string>& files, const std::string& file)
{
    recent_remove(files, file);
    files.insert(files.begin(), file);
    if (files.size() > MAX_RECENT_FILES)
    {
        files.resize(MAX_RECENT_FILES);
    }
}

void recent_remove(std::vector<std::string>& files, const std::string& file)
{
    for (size_t i = files.size(); i > 0; i--)
    {
        if (same_path(files[i - 1], file))
        {
            files.erase(files.begin() + (ptrdiff_t)(i - 1));
        }
    }
}

// ASCII letters ignoring case and / the same as \; good enough for paths Windows gave us.
static bool same_path(const std::string& a, const std::string& b)
{
    if (a.size() != b.size())
    {
        return false;
    }
    for (size_t i = 0; i < a.size(); i++)
    {
        char x = a[i] == '/' ? '\\' : a[i];
        char y = b[i] == '/' ? '\\' : b[i];
        x = x >= 'A' && x <= 'Z' ? (char)(x - 'A' + 'a') : x;
        y = y >= 'A' && y <= 'Z' ? (char)(y - 'A' + 'a') : y;
        if (x != y)
        {
            return false;
        }
    }
    return true;
}
