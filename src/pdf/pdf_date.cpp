#include "pdf/pdf_date.hpp"

#include <cstdio>

constexpr int SECONDS_PER_MINUTE = 60;
constexpr int MINUTES_PER_HOUR = 60;
constexpr size_t PDF_DATE_DIGITS = 14; // YYYYMMDDHHmmSS

bool pdf_date_from_time(time_t when, std::string& out)
{
    // One moment, two views: local time for the digits, and the local/UTC difference for the
    // offset, so they always agree.
    struct tm local;
    if (localtime_s(&local, &when) != 0)
    {
        return false;
    }
    struct tm local_copy = local;
    time_t local_as_utc = _mkgmtime(&local_copy);
    if (local_as_utc == (time_t)-1)
    {
        return false;
    }

    long long offset_minutes = ((long long)local_as_utc - (long long)when) / SECONDS_PER_MINUTE;
    char sign = offset_minutes < 0 ? '-' : '+';
    if (offset_minutes < 0)
    {
        offset_minutes = -offset_minutes;
    }

    char buffer[64];
    snprintf(buffer, sizeof(buffer), "D:%04d%02d%02d%02d%02d%02d%c%02lld'%02lld'",
             local.tm_year + 1900, local.tm_mon + 1, local.tm_mday, local.tm_hour, local.tm_min,
             local.tm_sec, sign, offset_minutes / MINUTES_PER_HOUR,
             offset_minutes % MINUTES_PER_HOUR);
    out = buffer;
    return true;
}

bool pdf_date_now(std::string& out)
{
    time_t now = time(nullptr);
    if (now == (time_t)-1)
    {
        return false;
    }
    return pdf_date_from_time(now, out);
}

std::string pdf_date_display(const std::string& pdf_date)
{
    size_t start = pdf_date.compare(0, 2, "D:") == 0 ? 2 : 0;
    if (pdf_date.size() < start + PDF_DATE_DIGITS)
    {
        return pdf_date;
    }
    for (size_t i = start; i < start + PDF_DATE_DIGITS; i++)
    {
        if (pdf_date[i] < '0' || pdf_date[i] > '9')
        {
            return pdf_date;
        }
    }

    const char* d = pdf_date.c_str() + start;
    char buffer[32];
    snprintf(buffer, sizeof(buffer), "%.4s-%.2s-%.2s %.2s:%.2s:%.2s", d, d + 4, d + 6, d + 8,
             d + 10, d + 12);
    return buffer;
}
