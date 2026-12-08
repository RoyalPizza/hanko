#include "log.hpp"

#include "utf8.hpp"

#include <windows.h>

#include <fcntl.h>
#include <io.h>

#include <cstdarg>
#include <cstdio>
#include <vector>

constexpr size_t MESSAGE_BUFFER_SIZE = 4096;

// The process has one log: these are genuinely single-instance.
static std::string log_file_path;
static std::string last_error;

static void log_write(FILE* stream, const char* prefix, const char* format, va_list arguments,
                      bool remember_error);
static void append_to_file(const char* prefix, const char* message);

void log_init()
{
    SetConsoleOutputCP(CP_UTF8);
}

bool log_open_file(const std::string& path)
{
    std::vector<wchar_t> wide_path;
    if (!utf8_to_wide(path, wide_path))
    {
        return false;
    }

    FILE* file = _wfopen(wide_path.data(), L"wb");
    if (file == nullptr)
    {
        return false;
    }
    fclose(file);
    log_file_path = path;
    return true;
}

void log_close_file()
{
    log_file_path.clear();
}

void log_info(const char* format, ...)
{
    va_list arguments;
    va_start(arguments, format);
    log_write(stderr, "info: ", format, arguments, false);
    va_end(arguments);
}

void log_warning(const char* format, ...)
{
    va_list arguments;
    va_start(arguments, format);
    log_write(stderr, "warning: ", format, arguments, false);
    va_end(arguments);
}

void log_error(const char* format, ...)
{
    va_list arguments;
    va_start(arguments, format);
    log_write(stderr, "error: ", format, arguments, true);
    va_end(arguments);
}

const std::string& log_last_error()
{
    return last_error;
}

void log_clear_last_error()
{
    last_error.clear();
}

void log_output(const char* format, ...)
{
    va_list arguments;
    va_start(arguments, format);
    vfprintf(stdout, format, arguments);
    fputc('\n', stdout);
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

static void log_write(FILE* stream, const char* prefix, const char* format, va_list arguments,
                      bool remember_error)
{
    // Most messages fit the stack buffer; longer ones are formatted again at their full size.
    va_list second_pass;
    va_copy(second_pass, arguments);
    char buffer[MESSAGE_BUFFER_SIZE];
    int needed = vsnprintf(buffer, sizeof(buffer), format, arguments);
    std::string message = needed >= 0 ? buffer : "(bad log format)";
    if (needed >= (int)sizeof(buffer))
    {
        std::vector<char> large((size_t)needed + 1);
        vsnprintf(large.data(), large.size(), format, second_pass);
        message = large.data();
    }
    va_end(second_pass);

    fputs(prefix, stream);
    fputs(message.c_str(), stream);
    fputc('\n', stream);

    if (remember_error)
    {
        last_error = message;
    }
    if (!log_file_path.empty())
    {
        append_to_file(prefix, message.c_str());
    }
}

// The file is opened for each message, so no FILE* outlives a call.
static void append_to_file(const char* prefix, const char* message)
{
    std::vector<wchar_t> wide_path;
    if (!utf8_to_wide(log_file_path, wide_path))
    {
        return;
    }

    FILE* file = _wfopen(wide_path.data(), L"ab");
    if (file == nullptr)
    {
        return;
    }
    fputs(prefix, file);
    fputs(message, file);
    fputc('\n', file);
    fclose(file);
}
