#pragma once

// All program output goes through here. Log messages go to stderr; command results that
// scripts read go to stdout through log_output. Every function appends a newline.

// Sets the console to UTF-8 so non-ASCII text prints correctly. Call once at startup.
void log_init();

// Informational message to stderr, prefixed "info: ".
void log_info(const char* format, ...);

// Warning to stderr, prefixed "warning: ".
void log_warning(const char* format, ...);

// Error to stderr, prefixed "error: ".
void log_error(const char* format, ...);

// Command result to stdout, no prefix.
void log_output(const char* format, ...);
