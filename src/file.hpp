#pragma once

#include <cstdint>
#include <string>
#include <vector>

// Reads a whole file into memory. path is UTF-8. Logs and returns false if the file can't be
// opened or read.
bool file_read_all(const std::string& path, std::vector<uint8_t>& out);
