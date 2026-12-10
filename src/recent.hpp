#pragma once

#include <string>
#include <vector>

// The files opened most recently, newest first, for File > Open Recent. Kept in
// %APPDATA%\Hanko\recent.ini, apart from the settings, as one "file = path" line each.

constexpr size_t MAX_RECENT_FILES = 7;

// The list's file in the app's AppData folder.
std::string recent_path();

// Reads the list from path; empty if there is none.
void recent_load(const std::string& path, std::vector<std::string>& files);

// Writes the list to path. Logs and returns false on failure.
bool recent_save(const std::string& path, const std::vector<std::string>& files);

// Puts file first, removing it from further down (paths compared ignoring case, as Windows
// does) and dropping the oldest past MAX_RECENT_FILES.
void recent_add(std::vector<std::string>& files, const std::string& file);

// Removes file from the list (a file that can't be opened any more).
void recent_remove(std::vector<std::string>& files, const std::string& file);
