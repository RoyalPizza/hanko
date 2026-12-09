#include "file.hpp"

#include "log.hpp"
#include "utf8.hpp"

#include <windows.h>

#include <cstdio>
#include <filesystem>
#include <system_error>

constexpr const wchar_t* TEMPORARY_PREFIX = L"~hanko-";
constexpr int MAX_TEMPORARY_TRIES = 1000;
constexpr DWORD FIRST_PATH_BUFFER = 260;
constexpr DWORD LONGEST_PATH = 32768; // the Windows limit for long paths, in UTF-16 units
#define APP_FOLDER_NAME "Hanko"

static FILE* file_open(const std::string& path, const wchar_t* mode);

bool file_read_all(const std::string& path, std::vector<uint8_t>& out)
{
    out.clear();

    FILE* file = file_open(path, L"rb");
    if (file == nullptr)
    {
        log_error("can't open %s", path.c_str());
        return false;
    }

    if (_fseeki64(file, 0, SEEK_END) != 0)
    {
        fclose(file);
        log_error("can't seek in %s", path.c_str());
        return false;
    }

    long long size = _ftelli64(file);
    if (size < 0 || _fseeki64(file, 0, SEEK_SET) != 0)
    {
        fclose(file);
        log_error("can't get the size of %s", path.c_str());
        return false;
    }

    out.resize((size_t)size);
    size_t read = fread(out.data(), 1, out.size(), file);
    fclose(file);

    if (read != out.size())
    {
        out.clear();
        log_error("can't read %s", path.c_str());
        return false;
    }

    return true;
}

bool file_write_all(const std::string& path, const std::vector<uint8_t>& data)
{
    std::vector<wchar_t> wide_path;
    if (!utf8_to_wide(path, wide_path))
    {
        log_error("not a valid path: %s", path.c_str());
        return false;
    }

    // A fresh, uniquely named file in the same folder, so the final rename stays on one drive
    // and can never land on an existing file. CREATE_NEW fails if the name is taken, so the
    // file is ours. (Not GetTempFileNameW: it is limited to MAX_PATH.)
    std::filesystem::path folder = std::filesystem::path(wide_path.data()).parent_path();
    if (folder.empty())
    {
        folder = L".";
    }
    std::wstring temporary;
    bool created = false;
    for (int attempt = 0; attempt < MAX_TEMPORARY_TRIES && !created; attempt++)
    {
        temporary =
            (folder /
             (std::wstring(TEMPORARY_PREFIX) + std::to_wstring(GetCurrentProcessId()) + L"-" +
              std::to_wstring(GetTickCount64()) + L"-" + std::to_wstring(attempt) + L".tmp"))
                .wstring();
        HANDLE handle = CreateFileW(temporary.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW,
                                    FILE_ATTRIBUTE_NORMAL, nullptr);
        if (handle != INVALID_HANDLE_VALUE)
        {
            CloseHandle(handle);
            created = true;
        }
        else if (GetLastError() != ERROR_FILE_EXISTS)
        {
            break;
        }
    }
    if (!created)
    {
        log_error("can't create a temporary file next to %s", path.c_str());
        return false;
    }
    const wchar_t* temporary_path = temporary.c_str();

    FILE* file = _wfopen(temporary_path, L"wb");
    if (file == nullptr)
    {
        DeleteFileW(temporary_path);
        log_error("can't open a temporary file next to %s", path.c_str());
        return false;
    }

    size_t written = fwrite(data.data(), 1, data.size(), file);
    bool flushed = fflush(file) == 0;
    bool closed = fclose(file) == 0;
    if (written != data.size() || !flushed || !closed)
    {
        DeleteFileW(temporary_path);
        log_error("can't write %s", path.c_str());
        return false;
    }

    // Replacing an existing file atomically needs the platform API (stdio can't).
    if (!MoveFileExW(temporary_path, wide_path.data(),
                     MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
    {
        DeleteFileW(temporary_path);
        log_error("can't replace %s", path.c_str());
        return false;
    }

    return true;
}

bool file_exists(const std::string& path)
{
    std::vector<wchar_t> wide_path;
    if (!utf8_to_wide(path, wide_path))
    {
        return false;
    }
    DWORD attributes = GetFileAttributesW(wide_path.data());
    return attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_DIRECTORY) == 0;
}

bool file_make_folder(const std::string& path)
{
    std::vector<wchar_t> wide;
    if (!utf8_to_wide(path, wide))
    {
        return false;
    }
    std::error_code error;
    std::filesystem::create_directories(std::filesystem::path(wide.data()), error);
    return !error;
}

std::string file_executable_folder()
{
    // GetModuleFileNameW truncates silently (returns the buffer size): grow until it fits.
    std::vector<wchar_t> path(FIRST_PATH_BUFFER);
    DWORD len = 0;
    while (true)
    {
        len = GetModuleFileNameW(nullptr, path.data(), (DWORD)path.size());
        if (len == 0 || len < path.size() || path.size() >= LONGEST_PATH)
        {
            break;
        }
        path.resize(path.size() * 2);
    }
    std::string folder;
    if (len == 0 || len >= path.size() || !utf8_from_wide(path.data(), folder))
    {
        return "";
    }
    size_t slash = folder.find_last_of("\\/");
    return slash == std::string::npos ? "" : folder.substr(0, slash + 1);
}

std::string file_windows_folder()
{
    // Called with no buffer, GetWindowsDirectoryW returns the size needed (with the NUL).
    UINT needed = GetWindowsDirectoryW(nullptr, 0);
    if (needed == 0)
    {
        return "";
    }
    std::vector<wchar_t> path(needed);
    UINT len = GetWindowsDirectoryW(path.data(), needed);
    std::string folder;
    if (len == 0 || len >= needed || !utf8_from_wide(path.data(), folder))
    {
        return "";
    }
    if (folder.back() != '\\')
    {
        folder += '\\';
    }
    return folder;
}

std::string file_app_data_folder()
{
    const wchar_t* app_data = _wgetenv(L"APPDATA");
    std::string folder;
    if (app_data == nullptr || !utf8_from_wide(app_data, folder) || folder.empty())
    {
        return file_executable_folder();
    }
    folder += "\\" APP_FOLDER_NAME "\\";

    std::vector<wchar_t> wide_folder;
    std::error_code error;
    if (!utf8_to_wide(folder, wide_folder))
    {
        return file_executable_folder();
    }
    std::filesystem::create_directories(std::filesystem::path(wide_folder.data()), error);
    if (error)
    {
        log_warning("can't create %s; using the program's folder", folder.c_str());
        return file_executable_folder();
    }
    return folder;
}

bool file_same(const std::string& path_a, const std::string& path_b)
{
    std::vector<wchar_t> wide_a;
    std::vector<wchar_t> wide_b;
    if (!utf8_to_wide(path_a, wide_a) || !utf8_to_wide(path_b, wide_b))
    {
        return false;
    }

    std::error_code error;
    bool same = std::filesystem::equivalent(std::filesystem::path(wide_a.data()),
                                            std::filesystem::path(wide_b.data()), error);
    return !error && same;
}

// Opens a file by UTF-8 path, so non-ASCII paths work on Windows.
static FILE* file_open(const std::string& path, const wchar_t* mode)
{
    std::vector<wchar_t> wide_path;
    if (!utf8_to_wide(path, wide_path))
    {
        return nullptr;
    }

    return _wfopen(wide_path.data(), mode);
}
