#include "utf8.hpp"

#include <windows.h>

bool utf8_from_wide(const wchar_t* wide, std::string& out)
{
    out.clear();
    if (wide[0] == L'\0')
    {
        return true;
    }

    int len = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, wide, -1, nullptr, 0, nullptr,
                                  nullptr);
    if (len <= 0)
    {
        return false;
    }

    // len counts the null terminator; std::string keeps its own.
    out.resize((size_t)len);
    int written = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, wide, -1, out.data(), len,
                                      nullptr, nullptr);
    if (written != len)
    {
        out.clear();
        return false;
    }

    out.resize((size_t)len - 1);
    return true;
}

bool utf8_to_wide(std::string_view text, std::vector<wchar_t>& out)
{
    out.clear();
    if (text.empty())
    {
        out.push_back(L'\0');
        return true;
    }

    int len = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(), (int)text.size(),
                                  nullptr, 0);
    if (len <= 0)
    {
        return false;
    }

    out.resize((size_t)len + 1);
    int written = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(),
                                      (int)text.size(), out.data(), len);
    if (written != len)
    {
        out.clear();
        return false;
    }

    out[(size_t)len] = L'\0';
    return true;
}
