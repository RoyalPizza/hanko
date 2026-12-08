#include "log.hpp"

#include <windows.h>

#include <fcntl.h>
#include <io.h>

#include <cstdarg>
#include <cstdio>

static void log_write(FILE* stream, const char* prefix, const char* format, va_list arguments);

void log_init()
{
    SetConsoleOutputCP(CP_UTF8);
}

void log_info(const char* format, ...)
{
    va_list arguments;
    va_start(arguments, format);
    log_write(stderr, "info: ", format, arguments);
    va_end(arguments);
}

void log_warning(const char* format, ...)
{
    va_list arguments;
    va_start(arguments, format);
    log_write(stderr, "warning: ", format, arguments);
    va_end(arguments);
}

void log_error(const char* format, ...)
{
    va_list arguments;
    va_start(arguments, format);
    log_write(stderr, "error: ", format, arguments);
    va_end(arguments);
}

void log_output(const char* format, ...)
{
    va_list arguments;
    va_start(arguments, format);
    log_write(stdout, "", format, arguments);
    va_end(arguments);
}

bool log_output_bytes(const uint8_t* data, size_t len)
{
    if (fflush(stdout) != 0)
    {
        return false;
    }

    int old_mode = _setmode(_fileno(stdout), _O_BINARY);
    if (old_mode == -1)
    {
        return false;
    }

    size_t written = fwrite(data, 1, len, stdout);
    bool flushed = fflush(stdout) == 0;
    _setmode(_fileno(stdout), old_mode);
    return written == len && flushed;
}

static void log_write(FILE* stream, const char* prefix, const char* format, va_list arguments)
{
    fputs(prefix, stream);
    vfprintf(stream, format, arguments);
    fputc('\n', stream);
}
