#pragma once

#include <cstdint>
#include <string>
#include <vector>

// Reads a whole file into memory. path is UTF-8. Logs and returns false if the file can't be
// opened or read.
bool file_read_all(const std::string& path, std::vector<uint8_t>& out);

// Writes data to path, replacing the file if it exists. Writes a temporary file next to it and
// then swaps it in, so a failed write never leaves a half-written file. path is UTF-8. Logs and
// returns false on failure.
bool file_write_all(const std::string& path, const std::vector<uint8_t>& data);

// True if a file (not a folder) exists at path (UTF-8).
bool file_exists(const std::string& path);

// Creates a folder (and its parents) if it doesn't exist. path is UTF-8. Returns false if it
// can't.
bool file_make_folder(const std::string& path);

// The folder the running executable is in, with a trailing backslash, or "" if unknown.
std::string file_executable_folder();

// The Windows folder (e.g. C:\Windows\), with a trailing backslash, or "" if unknown.
std::string file_windows_folder();

// The app's folder for settings: %APPDATA%\Hanko\ (with a trailing backslash), created if
// missing. Falls back to the executable's folder if APPDATA isn't set or can't be used.
std::string file_app_data_folder();

// True if both paths name the same existing file.
bool file_same(const std::string& path_a, const std::string& path_b);
