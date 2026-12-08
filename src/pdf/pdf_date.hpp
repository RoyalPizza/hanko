#pragma once

#include <ctime>
#include <string>

// PDF dates, ISO 32000-1 §7.9.4: D:YYYYMMDDHHmmSS+HH'mm' in local time with its UTC offset.

// The PDF date for a moment. Returns false if the time can't be converted.
bool pdf_date_from_time(time_t when, std::string& out);

// The current time as a PDF date. Returns false if the clock can't be read.
bool pdf_date_now(std::string& out);

// "YYYY-MM-DD HH:MM:SS" for showing a PDF date; the input unchanged if it isn't one.
std::string pdf_date_display(const std::string& pdf_date);
