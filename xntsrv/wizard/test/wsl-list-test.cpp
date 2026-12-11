/*
 * Unit test for wsl-list.h: reading `wsl.exe --list --verbose`.  Runs as a
 * ctest; prints a line per check and exits 1 if any failed.
 *
 * SPDX-License-Identifier: MIT
 */
#include "../wsl-list.h"

#include <cstdio>
#include <string>

static int failures;

static void Check(const char *what, bool ok)
{
    std::printf("%s  %s\n", ok ? "ok  " : "FAIL", what);
    failures += !ok;
}

/* UTF-16LE bytes of an ASCII string, optionally with a byte-order mark. */
static std::string Utf16(const std::string &s, bool bom = false)
{
    std::string out = bom ? std::string("\xff\xfe", 2) : std::string();
    for (char c : s) {
        out += c;
        out += '\0';
    }
    return out;
}

int main()
{
    /* As captured: header, the default Ubuntu (running), archlinux (stopped). */
    static const char captured[] =
#include "captured.inc"
        ;
    auto list = xnt::ParseWslListVerbose(xnt::DecodeWslOutput(std::string(captured, sizeof captured - 1)));
    Check("captured: two distributions", list.size() == 2);
    Check("captured: Ubuntu-24.04 is the default, WSL 2",
          list.size() > 0 && list[0].name == L"Ubuntu-24.04" && list[0].isDefault && list[0].version == 2);
    Check("captured: archlinux, not the default, WSL 2",
          list.size() > 1 && list[1].name == L"archlinux" && !list[1].isDefault && list[1].version == 2);

    /* A translated header and states, a byte-order mark, a WSL 1 distribution. */
    list = xnt::ParseWslListVerbose(xnt::DecodeWslOutput(Utf16(
        "  NAME            STATUS          VERSION\r\n"
        "  Debian          Beendet         1\r\n"
        "* openSUSE-Tumbleweed   Wird ausgefuehrt   2\r\n",
        true)));
    Check("translated: two distributions", list.size() == 2);
    Check("translated: Debian is WSL 1", list.size() > 0 && list[0].name == L"Debian" && list[0].version == 1);
    Check("translated: the default has a two-word state",
          list.size() > 1 && list[1].name == L"openSUSE-Tumbleweed" && list[1].isDefault && list[1].version == 2);

    /* WSL_UTF8=1: UTF-8, LF only. */
    list = xnt::ParseWslListVerbose(xnt::DecodeWslOutput("  NAME STATE VERSION\n* Alpine Stopped 2\n"));
    Check("UTF-8: one distribution, the default", list.size() == 1 && list[0].name == L"Alpine" && list[0].isDefault);

    /* No distributions: only the header, or nothing. */
    Check("only a header: none", xnt::ParseWslListVerbose(xnt::DecodeWslOutput(Utf16("  NAME STATE VERSION\r\n"))).empty());
    Check("nothing: none", xnt::ParseWslListVerbose(xnt::DecodeWslOutput("")).empty());

    return failures ? 1 : 0;
}
