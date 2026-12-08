#include "file.hpp"

#include "log.hpp"
#include "utf8.hpp"

#include <cstdio>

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
