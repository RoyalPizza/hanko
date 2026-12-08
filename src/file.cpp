#include "file.hpp"

#include "log.hpp"
#include "utf8.hpp"

#include <windows.h>

#include <cstdio>
#include <filesystem>
#include <system_error>

constexpr const wchar_t* TEMPORARY_PREFIX = L"pdf";
constexpr const char* APP_FOLDER_NAME = "Hanko";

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
    // and can never land on an existing file. GetTempFileNameW creates it empty.
    std::filesystem::path folder = std::filesystem::path(wide_path.data()).parent_path();
    if (folder.empty())
    {
        folder = L".";
    }
    wchar_t temporary_path[MAX_PATH];
    if (GetTempFileNameW(folder.c_str(), TEMPORARY_PREFIX, 0, temporary_path) == 0)
    {
        log_error("can't create a temporary file next to %s", path.c_str());
        return false;
    }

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

std::string file_executable_folder()
{
    wchar_t path[MAX_PATH];
    DWORD len = GetModuleFileNameW(nullptr, path, MAX_PATH);
    std::string folder;
    if (len == 0 || len >= MAX_PATH || !utf8_from_wide(path, folder))
    {
        return "";
    }
    size_t slash = folder.find_last_of("\\/");
    return slash == std::string::npos ? "" : folder.substr(0, slash + 1);
}

std::string file_app_data_folder()
{
    const wchar_t* app_data = _wgetenv(L"APPDATA");
    std::string folder;
    if (app_data == nullptr || !utf8_from_wide(app_data, folder) || folder.empty())
    {
        return file_executable_folder();
    }
    folder += std::string("\\") + APP_FOLDER_NAME + "\\";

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
