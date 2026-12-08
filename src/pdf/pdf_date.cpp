#include "pdf/pdf_date.hpp"

#include <windows.h>

#include <cstdint>
#include <cstdio>

constexpr int64_t FILETIME_TICKS_PER_MINUTE = 600000000LL; // 100 ns ticks

static int64_t filetime_ticks(const SYSTEMTIME& time, bool& ok);

bool pdf_date_now(std::string& out)
{
    // One clock reading, converted to local time, so the date and offset always agree.
    SYSTEMTIME utc;
    SYSTEMTIME local;
    GetSystemTime(&utc);
    if (!SystemTimeToTzSpecificLocalTime(nullptr, &utc, &local))
    {
        return false;
    }

    bool ok = true;
    int64_t difference = filetime_ticks(local, ok) - filetime_ticks(utc, ok);
    if (!ok)
    {
        return false;
    }

    int offset_minutes =
        (int)((difference + (difference >= 0 ? 1 : -1) * FILETIME_TICKS_PER_MINUTE / 2) /
              FILETIME_TICKS_PER_MINUTE);
    char sign = offset_minutes < 0 ? '-' : '+';
    if (offset_minutes < 0)
    {
        offset_minutes = -offset_minutes;
    }

    char buffer[64];
    snprintf(buffer, sizeof(buffer), "D:%04u%02u%02u%02u%02u%02u%c%02d'%02d'", local.wYear,
             local.wMonth, local.wDay, local.wHour, local.wMinute, local.wSecond, sign,
             offset_minutes / 60, offset_minutes % 60);
    out = buffer;
    return true;
}

static int64_t filetime_ticks(const SYSTEMTIME& time, bool& ok)
{
    FILETIME file_time;
    if (!SystemTimeToFileTime(&time, &file_time))
    {
        ok = false;
        return 0;
    }

    return ((int64_t)file_time.dwHighDateTime << 32) | file_time.dwLowDateTime;
}
