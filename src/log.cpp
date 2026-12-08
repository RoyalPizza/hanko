#include "log.hpp"

#include <windows.h>

#include <cstdarg>
#include <cstdio>

static void log_write(FILE* stream, const char* prefix, const char* format, va_list args);

void log_init()
{
    SetConsoleOutputCP(CP_UTF8);
}

void log_info(const char* format, ...)
{
    va_list args;
    va_start(args, format);
    log_write(stderr, "info: ", format, args);
    va_end(args);
}

void log_warning(const char* format, ...)
{
    va_list args;
    va_start(args, format);
    log_write(stderr, "warning: ", format, args);
    va_end(args);
}

void log_error(const char* format, ...)
{
    va_list args;
    va_start(args, format);
    log_write(stderr, "error: ", format, args);
    va_end(args);
}

void log_output(const char* format, ...)
{
    va_list args;
    va_start(args, format);
    log_write(stdout, "", format, args);
    va_end(args);
}

static void log_write(FILE* stream, const char* prefix, const char* format, va_list args)
{
    fputs(prefix, stream);
    vfprintf(stream, format, args);
    fputc('\n', stream);
}
