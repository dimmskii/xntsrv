/*
 * Reading `wsl.exe --list --verbose`: the user's WSL distributions, which
 * one is WSL's default, and which WSL version each is.
 *
 * wsl.exe writes UTF-16 (little-endian, usually without a byte-order mark),
 * or UTF-8 when WSL_UTF8=1 is set; both are read.  Its first line is a
 * header in the user's language ("NAME STATE VERSION"), and its rows look
 * like "* Ubuntu-24.04    Running    2": a "*" for the default, the name
 * (distribution names have no spaces), the state (also translated, so not
 * used), and the version last.
 *
 * SPDX-License-Identifier: MIT
 */
#pragma once

#include <string>
#include <vector>

namespace xnt {

struct WslDistribution {
    std::wstring name;
    bool isDefault = false;
    int version = 0; /* 1 or 2; 0 if it could not be read */
};

/* wsl.exe's output as text: UTF-16LE (with or without a byte-order mark)
 * when every other byte of the first characters is zero, else UTF-8. */
inline std::wstring DecodeWslOutput(const std::string &bytes)
{
    size_t start = 0;
    bool utf16 = false;
    if (bytes.size() >= 2 && (unsigned char)bytes[0] == 0xFF && (unsigned char)bytes[1] == 0xFE) {
        utf16 = true;
        start = 2;
    } else if (bytes.size() >= 2) {
        size_t zeros = 0, pairs = 0;
        for (size_t i = 1; i < bytes.size() && pairs < 16; i += 2, pairs++)
            zeros += bytes[i] == '\0';
        utf16 = pairs > 0 && zeros * 2 >= pairs;
    }
    std::wstring text;
    if (utf16) {
        for (size_t i = start; i + 1 < bytes.size(); i += 2)
            text += (wchar_t)((unsigned char)bytes[i] | ((unsigned char)bytes[i + 1] << 8));
        return text;
    }
    /* UTF-8, for the characters a distribution name or header can hold. */
    for (size_t i = 0; i < bytes.size();) {
        unsigned char c = (unsigned char)bytes[i];
        unsigned cp = c;
        size_t n = 1;
        if (c >= 0xF0 && i + 3 < bytes.size())
            cp = ((c & 7u) << 18) | (((unsigned char)bytes[i + 1] & 63u) << 12) |
                 (((unsigned char)bytes[i + 2] & 63u) << 6) | ((unsigned char)bytes[i + 3] & 63u),
            n = 4;
        else if (c >= 0xE0 && i + 2 < bytes.size())
            cp = ((c & 15u) << 12) | (((unsigned char)bytes[i + 1] & 63u) << 6) | ((unsigned char)bytes[i + 2] & 63u),
            n = 3;
        else if (c >= 0xC0 && i + 1 < bytes.size())
            cp = ((c & 31u) << 6) | ((unsigned char)bytes[i + 1] & 63u), n = 2;
        if (cp >= 0x10000) {
            cp -= 0x10000;
            text += (wchar_t)(0xD800 + (cp >> 10));
            text += (wchar_t)(0xDC00 + (cp & 0x3FF));
        } else {
            text += (wchar_t)cp;
        }
        i += n;
    }
    return text;
}

/* The distributions in `wsl.exe --list --verbose` text. */
inline std::vector<WslDistribution> ParseWslListVerbose(const std::wstring &text)
{
    std::vector<WslDistribution> list;
    std::vector<std::wstring> lines;
    std::wstring line;
    for (wchar_t c : text + L"\n") {
        if (c == L'\n') {
            lines.push_back(line);
            line.clear();
        } else if (c != L'\r' && c != L'\0' && c != 0xFEFF) {
            line += c;
        }
    }
    for (size_t i = 1; i < lines.size(); i++) { /* lines[0] is the header */
        std::vector<std::wstring> words;
        std::wstring word;
        for (wchar_t c : lines[i] + L" ") {
            if (c == L' ' || c == L'\t') {
                if (!word.empty())
                    words.push_back(word);
                word.clear();
            } else {
                word += c;
            }
        }
        WslDistribution d;
        if (!words.empty() && words[0] == L"*") {
            d.isDefault = true;
            words.erase(words.begin());
        }
        if (words.size() < 2) /* a name and at least a version */
            continue;
        d.name = words[0];
        const std::wstring &v = words.back();
        d.version = v == L"1" ? 1 : v == L"2" ? 2 : 0;
        list.push_back(d);
    }
    return list;
}

} /* namespace xnt */
