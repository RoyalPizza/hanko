#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

// All program output goes through here. Log messages go to stderr (and to the log file, if one
// is open); command results that scripts read go to stdout through log_output. Every function
// appends a newline.

// Sets the console to UTF-8 so non-ASCII text prints correctly. Call once at startup.
void log_init();

// Also writes every log message to the file at path (UTF-8), each line with the local date and
// time. The file of the run before is kept as previous_path (if not empty); the new one starts
// empty and stops growing at 10 MB. For the GUI, which has no console. Returns
// false if the file can't be created.
bool log_open_file(const std::string& path, const std::string& previous_path);

// Closes the log file, if open.
void log_close_file();

// Informational message, prefixed "info: ".
void log_info(const char* format, ...);

// Warning, prefixed "warning: ".
void log_warning(const char* format, ...);

// Error, prefixed "error: ". Also remembered as the last error.
void log_error(const char* format, ...);

// The most recent error message (without prefix), or "" if there was none since the last clear.
const std::string& log_last_error();

void log_clear_last_error();

// Command result to stdout, no prefix.
void log_output(const char* format, ...);

// Raw bytes to stdout, unchanged (no newline translation). Returns false if writing fails.
bool log_output_bytes(const uint8_t* data, size_t len);
