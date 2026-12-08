#pragma once

#include <string>
#include <vector>

// INI files, hand-parsed: "[section]" lines, "key = value" lines, comments starting with ';' or
// '#'. A section name may repeat; each occurrence is its own section (used for lists, like one
// [stamp] per stamp template). Keys may repeat inside a section too.

struct IniEntry
{
    int section = -1; // index into IniFile::sections, -1 before the first section
    std::string key;
    std::string value;
};

struct IniFile
{
    std::vector<std::string> sections; // names, in file order
    std::vector<IniEntry> entries;     // in file order
};

// Parses INI text.
void ini_parse(const std::string& text, IniFile& out);

// The file as INI text.
std::string ini_format(const IniFile& file);

// Parses INI text.
void ini_parse(const std::string& text, IniFile& out);

// The file as INI text.
std::string ini_format(const IniFile& file);

// Reads path (UTF-8). Returns false if the file doesn't exist or can't be read; out is empty then.
bool ini_load(const std::string& path, IniFile& out);

// Writes the file, replacing it. Logs and returns false on failure.
bool ini_save(const std::string& path, const IniFile& file);

// Starts a new section and returns its index.
int ini_add_section(IniFile& file, const std::string& name);

void ini_add(IniFile& file, int section, const std::string& key, const std::string& value);

// First value of key in section, or fallback.
std::string ini_get(const IniFile& file, int section, const std::string& key,
                    const std::string& fallback);
