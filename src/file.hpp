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

// True if both paths name the same existing file.
bool file_same(const std::string& path_a, const std::string& path_b);
