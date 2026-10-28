// Text editor TE2-5 (spec s5.3): reads share READ|WRITE|DELETE so a running
// writer keeps writing; the canonical path collapses case, 8.3 names and
// junctions into one document key. Windows only (share modes, 8.3 names,
// junctions); the portable half is TextFilePortableTest.cpp (R3-10).
#if defined(_WIN32)
#include <catch2/catch_test_macros.hpp>

#include "TextEditor/Document/TextFileIO.hpp"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <algorithm>
#include <cstdlib>
#include <cwctype>
#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>
#include <utility>

using namespace Arcane::Editor;

namespace
{
    struct ScratchDir
    {
        std::filesystem::path dir;
        explicit ScratchDir(const char* name) : dir(std::filesystem::temp_directory_path() / name)
        {
            std::error_code ec;
            std::filesystem::remove_all(dir, ec);
            std::filesystem::create_directories(dir);
        }
        ~ScratchDir()
        {
            std::error_code ec;
            std::filesystem::remove_all(dir, ec);
        }
    };

    // Closes the handle on every exit path, so a failing REQUIRE cannot leak it.
    struct HandleGuard
    {
        HANDLE h;
        explicit HandleGuard(HANDLE v) : h(v) {}
        ~HandleGuard() { if (h != INVALID_HANDLE_VALUE) ::CloseHandle(h); }
        HandleGuard(const HandleGuard&) = delete;
        HandleGuard& operator=(const HandleGuard&) = delete;
    };

    // Restores a normal attribute set on every exit path (a read-only file cannot be removed).
    struct AttributeGuard
    {
        std::filesystem::path p;
        explicit AttributeGuard(std::filesystem::path v) : p(std::move(v)) {}
        ~AttributeGuard() { ::SetFileAttributesW(p.c_str(), FILE_ATTRIBUTE_NORMAL); }
    };

    void WriteAll(const std::filesystem::path& p, std::string_view bytes)
    {
        std::ofstream(p, std::ios::binary).write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    }
}

TEST_CASE("text file io: a file another handle holds open for writing still reads", "[text-io]")
{
    const ScratchDir s("arcane-te2-read-shared");
    const std::filesystem::path p = s.dir / "game.log";
    WriteAll(p, "line 1\nline 2\n");
    const HandleGuard writerGuard(::CreateFileW(p.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                                                OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr));
    const HANDLE writer = writerGuard.h;
    REQUIRE(writer != INVALID_HANDLE_VALUE);

    // A reader that does not share WRITE is refused while the writer holds the file...
    HANDLE plain = ::CreateFileW(p.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    const DWORD plainError = ::GetLastError();
    CHECK(plain == INVALID_HANDLE_VALUE);
    CHECK(plainError == ERROR_SHARING_VIOLATION);
    if (plain != INVALID_HANDLE_VALUE) ::CloseHandle(plain);

    // ...the text editor's read shares READ|WRITE|DELETE and gets the bytes.
    const ReadOutcome r = ReadFileShared(p, 1024);
    CHECK(r.ok);
    CHECK(r.bytes == "line 1\nline 2\n");
    CHECK(r.stamp.exists);
    CHECK(r.stamp.size == 14u);

    // The writer keeps writing; a range read sees the new tail.
    DWORD wrote = 0;
    ::SetFilePointer(writer, 0, nullptr, FILE_END);
    REQUIRE(::WriteFile(writer, "line 3\n", 7, &wrote, nullptr));
    const auto tail = ReadRangeShared(p, 14, 7);
    REQUIRE(tail.has_value());
    CHECK(*tail == "line 3\n");
    CHECK(StatFile(p).size == 21u);
}

TEST_CASE("text file io: the size limit, a missing file and the stat", "[text-io]")
{
    const ScratchDir s("arcane-te2-read-limits");
    const std::filesystem::path p = s.dir / "notes.txt";
    WriteAll(p, "0123456789");
    const ReadOutcome big = ReadFileShared(p, 4);
    CHECK_FALSE(big.ok);
    CHECK(big.tooLarge);
    CHECK(big.bytes.empty());
    CHECK(big.stamp.size == 10u);                      // the stat is still reported

    const ReadOutcome missing = ReadFileShared(s.dir / "gone.txt", 1024);
    CHECK_FALSE(missing.ok);
    CHECK(missing.win32Error == ERROR_FILE_NOT_FOUND);
    CHECK_FALSE(StatFile(s.dir / "gone.txt").exists);

    const AttributeGuard attrGuard(p);
    REQUIRE(::SetFileAttributesW(p.c_str(), FILE_ATTRIBUTE_READONLY));
    const FileStamp st = StatFile(p);
    CHECK(st.exists);
    CHECK(st.size == 10u);
    CHECK((st.attributes & FILE_ATTRIBUTE_READONLY) != 0);
    CHECK(st.mtime != 0);
    REQUIRE(::SetFileAttributesW(p.c_str(), FILE_ATTRIBUTE_NORMAL));
    CHECK(FileIndexOf(p) != 0u);
}

TEST_CASE("text file io: the canonical path resolves case, 8.3 names and junctions to one key", "[text-io]")
{
    const ScratchDir s("arcane-te2-canonical");
    const std::filesystem::path dir = s.dir / "Some Folder With Spaces";
    std::filesystem::create_directories(dir);
    const std::filesystem::path p = dir / "ReadMe.Notes.md";
    WriteAll(p, "x");

    const auto canon = CanonicalFilePath(p);
    REQUIRE(canon.has_value());
    CHECK_FALSE(canon->wstring().starts_with(L"\\\\?\\"));   // the \\?\ prefix is stripped

    std::wstring upper = p.wstring();
    std::transform(upper.begin(), upper.end(), upper.begin(), [](wchar_t c) { return static_cast<wchar_t>(std::towupper(c)); });
    CHECK(CanonicalFilePath(upper) == canon);                 // case

    std::wstring shortName(32768, L'\0');
    const DWORD n = ::GetShortPathNameW(p.c_str(), shortName.data(), static_cast<DWORD>(shortName.size()));
    shortName.resize(n);
    if (n == 0 || std::filesystem::path(shortName) == p)
        WARN("8.3 names are disabled on this volume -- the short-name leg did not run");
    else
        CHECK(CanonicalFilePath(shortName) == canon);         // 8.3

    const std::filesystem::path link = s.dir / "jn";
    const std::wstring cmd = L"cmd /c mklink /J \"" + link.wstring() + L"\" \"" + dir.wstring() + L"\" >nul 2>&1";
    if (_wsystem(cmd.c_str()) == 0)
    {
        CHECK(CanonicalFilePath(link / "ReadMe.Notes.md") == canon);   // junction
        ::RemoveDirectoryW(link.c_str());                             // the junction only, never its target
    }
    else
        WARN("mklink /J failed -- the junction leg did not run");

    CHECK_FALSE(CanonicalFilePath(dir / "missing.md").has_value());
}
#endif   // _WIN32
