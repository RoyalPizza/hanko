#pragma once

#include <string>

// The current local time as a PDF date, ISO 32000-1 §7.9.4: D:YYYYMMDDHHmmSS+HH'mm'.
// Returns false if the system clock can't be read.
bool pdf_date_now(std::string& out);
