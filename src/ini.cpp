#include "ini.hpp"

#include "file.hpp"

#include <cstdint>

static std::string trim(const std::string& text);

void ini_parse(const std::string& input, IniFile& out)
{
    out = IniFile{};
    std::string text = input;
    // A UTF-8 byte order mark (Notepad adds one) isn't part of the first line.
    if (text.size() >= 3 && (uint8_t)text[0] == 0xEF && (uint8_t)text[1] == 0xBB &&
        (uint8_t)text[2] == 0xBF)
    {
        text.erase(0, 3);
    }

    int section = -1;
    size_t start = 0;
    while (start <= text.size())
    {
        size_t end = text.find('\n', start);
        if (end == std::string::npos)
        {
            end = text.size();
        }
        std::string line = trim(text.substr(start, end - start));
        start = end + 1;

        if (line.empty() || line[0] == ';' || line[0] == '#')
        {
            continue;
        }
        if (line.front() == '[' && line.back() == ']')
        {
            section = ini_add_section(out, trim(line.substr(1, line.size() - 2)));
            continue;
        }

        size_t equals = line.find('=');
        if (equals == std::string::npos)
        {
            continue;
        }
        std::string value = line.substr(equals + 1);
        // " ; comment" after a value.
        size_t comment = value.find(" ;");
        if (comment != std::string::npos)
        {
            value = value.substr(0, comment);
        }
        ini_add(out, section, trim(line.substr(0, equals)), trim(value));
    }
}

std::string ini_format(const IniFile& file)
{
    std::string text;
    for (const IniEntry& entry : file.entries)
    {
        if (entry.section < 0)
        {
            text += entry.key + " = " + entry.value + "\n";
        }
    }
    for (size_t section = 0; section < file.sections.size(); section++)
    {
        if (!text.empty())
        {
            text += "\n";
        }
        text += "[" + file.sections[section] + "]\n";
        for (const IniEntry& entry : file.entries)
        {
            if (entry.section == (int)section)
            {
                text += entry.key + " = " + entry.value + "\n";
            }
        }
    }
    return text;
}

bool ini_load(const std::string& path, IniFile& out)
{
    out = IniFile{};
    std::vector<uint8_t> data;
    if (!file_exists(path) || !file_read_all(path, data))
    {
        return false;
    }

    ini_parse(std::string(data.begin(), data.end()), out);
    return true;
}

bool ini_save(const std::string& path, const IniFile& file)
{
    std::string text = ini_format(file);
    return file_write_all(path, std::vector<uint8_t>(text.begin(), text.end()));
}

int ini_add_section(IniFile& file, const std::string& name)
{
    file.sections.push_back(name);
    return (int)file.sections.size() - 1;
}

void ini_add(IniFile& file, int section, const std::string& key, const std::string& value)
{
    IniEntry entry;
    entry.section = section;
    entry.key = key;
    entry.value = value;
    file.entries.push_back(entry);
}

std::string ini_get(const IniFile& file, int section, const std::string& key,
                    const std::string& fallback)
{
    for (const IniEntry& entry : file.entries)
    {
        if (entry.section == section && entry.key == key)
        {
            return entry.value;
        }
    }
    return fallback;
}

static std::string trim(const std::string& text)
{
    size_t first = text.find_first_not_of(" \t\r");
    if (first == std::string::npos)
    {
        return "";
    }
    size_t last = text.find_last_not_of(" \t\r");
    return text.substr(first, last - first + 1);
}
