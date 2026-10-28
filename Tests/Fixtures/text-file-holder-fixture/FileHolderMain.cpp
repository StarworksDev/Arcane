// text-file-holder-fixture: holds ONE file open with a chosen access and share
// mode until its stdin reaches EOF, so ArcaneTests can prove the text save's
// sharing-violation, overwrite-in-place and Restart Manager paths against a
// REAL second process (TextFileHoldersTest.cpp). Its own premake project (a
// second wmain cannot live in ArcaneTests); plain Win32, no engine code.
//
//   text-file-holder-fixture <path> <access: r|w|rw> <share: none|r|rw|rwd>
//
// Prints "HELD <pid>\n" once the handle is open (or "ERROR <code>\n" and exits
// 1), then blocks until stdin closes, closes the handle and exits 0.

#include <cstdio>
#include <string_view>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

int wmain(int argc, wchar_t** argv)
{
    if (argc != 4)
    {
        std::fputs("usage: text-file-holder-fixture <path> <r|w|rw> <none|r|rw|rwd>\n", stderr);
        return 2;
    }
    const std::wstring_view access(argv[2]);
    const std::wstring_view share(argv[3]);
    DWORD a = 0;
    if (access.find(L'r') != std::wstring_view::npos) a |= GENERIC_READ;
    if (access.find(L'w') != std::wstring_view::npos) a |= GENERIC_WRITE;
    DWORD s = 0;
    if (share != L"none")
    {
        if (share.find(L'r') != std::wstring_view::npos) s |= FILE_SHARE_READ;
        if (share.find(L'w') != std::wstring_view::npos) s |= FILE_SHARE_WRITE;
        if (share.find(L'd') != std::wstring_view::npos) s |= FILE_SHARE_DELETE;
    }
    HANDLE h = ::CreateFileW(argv[1], a, s, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE)
    {
        std::printf("ERROR %lu\n", ::GetLastError());
        std::fflush(stdout);
        return 1;
    }
    std::printf("HELD %lu\n", ::GetCurrentProcessId());
    std::fflush(stdout);
    HANDLE in = ::GetStdHandle(STD_INPUT_HANDLE);
    char buf[64];
    DWORD got = 0;
    while (::ReadFile(in, buf, sizeof(buf), &got, nullptr) && got > 0) {}
    ::CloseHandle(h);
    return 0;
}
