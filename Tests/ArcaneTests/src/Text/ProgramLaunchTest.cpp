// TE7-5: launching a custom program opener (text editor spec s5.6). The pure
// halves, plus one [witness] that really CreateProcessW's the
// arcbuild-process-fixture exe and reads back the argv it received. The
// witness launches HIDDEN (LaunchOptions::hideWindow, controller ruling
// 11-18): the desk is the user's gaming PC and a test opens no window.
#include <catch2/catch_test_macros.hpp>

#include "Helpers/TestEnvironment.hpp"
#include "Project/ModuleBuild.hpp"
#include "Project/Openers/ProgramLaunch.hpp"

#include <chrono>
#include <cstdlib>
#include <cwchar>
#include <cwctype>
#include <filesystem>
#include <fstream>
#include <string>
#include <thread>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>   // GetFileAttributesW: find a real execution alias for the 7.1 case
#endif

namespace fs = std::filesystem;
using namespace Arcane::Editor::Openers;

namespace
{
    fs::path FixtureExe()
    {
        return (Arcane::Editor::ModuleBuild::ExeDir() / ".." / "arcbuild-process-fixture" / "arcbuild-process-fixture.exe")
            .lexically_normal();
    }

    // The fixture writes its lines with an fflush each; CWD: is last.
    std::vector<std::string> WaitForRecord(const fs::path& record)
    {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
        while (std::chrono::steady_clock::now() < deadline)
        {
            std::vector<std::string> lines;
            std::ifstream in(record, std::ios::binary);
            for (std::string line; std::getline(in, line);)
                lines.push_back(line);
            if (!lines.empty() && lines.back().starts_with("CWD:"))
                return lines;
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
        }
        return {};
    }
}

TEST_CASE("ClassifyCreateProcessError maps the Win32 codes a launch meets", "[text-openers]")
{
    CHECK(ClassifyCreateProcessError(2) == LaunchError::ProgramNotFound);     // ERROR_FILE_NOT_FOUND
    CHECK(ClassifyCreateProcessError(3) == LaunchError::ProgramNotFound);     // ERROR_PATH_NOT_FOUND
    CHECK(ClassifyCreateProcessError(5) == LaunchError::AccessDenied);        // ERROR_ACCESS_DENIED
    CHECK(ClassifyCreateProcessError(193) == LaunchError::NotAProgram);       // ERROR_BAD_EXE_FORMAT
    CHECK(ClassifyCreateProcessError(740) == LaunchError::NeedsElevation);    // ERROR_ELEVATION_REQUIRED
    CHECK(ClassifyCreateProcessError(1450) == LaunchError::Failed);
    for (int e = static_cast<int>(LaunchError::NoProgram); e <= static_cast<int>(LaunchError::Unsupported); ++e)
        CHECK_FALSE(DescribeLaunchError(static_cast<LaunchError>(e)).empty());
}

TEST_CASE("ResolveProgram: absolute paths, bare names on the given PATH, nothing else", "[text-openers]")
{
    Arcane::Test::TempDir dir("openers_resolve");
    { std::ofstream(dir.path / "tool.exe") << "MZ"; }
    { std::ofstream(dir.path / "script.cmd") << "@echo off"; }
    const std::string search = PathUtf8(dir.path);
    const fs::path tool = dir.path / "tool.exe";
#ifdef _WIN32
    // equivalent(), not ==: ResolveProgram appends the spelling ".EXE", and
    // NTFS names are case-insensitive while path::operator== is not. (Windows
    // only, R3-10: a case-sensitive file system has no "tool.EXE".)
    const fs::path bare = ResolveProgram("tool", search);
    REQUIRE_FALSE(bare.empty());
    CHECK(fs::equivalent(bare, tool));
#endif
    const fs::path named = ResolveProgram("tool.exe", search);
    REQUIRE_FALSE(named.empty());
    CHECK(fs::equivalent(named, tool));
    const fs::path absolute = ResolveProgram(PathUtf8(tool), "");
    REQUIRE_FALSE(absolute.empty());
    CHECK(fs::equivalent(absolute, tool));
    CHECK(ResolveProgram("missing", search).empty());
    CHECK(ResolveProgram("sub\\tool.exe", search).empty());   // relative with a folder: refused
    CHECK(ResolveProgram("", search).empty());
    CHECK(ResolveProgram(PathUtf8(tool) + ":stream", "").empty());   // an alternate data stream: refused
    CHECK(ProgramFileExists(tool));
    CHECK_FALSE(ProgramFileExists(dir.path));                        // a folder is not a program
    CHECK_FALSE(ProgramFileExists(dir.path / "missing.exe"));
}

TEST_CASE("IsBatchFile: .bat/.cmd in any case, trailing dots and spaces stripped (D-R6)", "[text-openers]")
{
    for (const char* name : { "x.bat", "x.cmd", "X.CMD", "x.Bat", "x.cmd.", "x.bat ", "x.cmd. . ", "C:\\a b\\run.cmd..." })
    {
        INFO(name);
        CHECK(IsBatchFile(fs::path(name)));
    }
    for (const char* name : { "x.exe", "cmd", "x.cmdx", "x.bat.exe", "x.", "" })
    {
        INFO(name);
        CHECK_FALSE(IsBatchFile(fs::path(name)));
    }
}

TEST_CASE("Launch flags: own console, break away from the editor's job, retry without it only on access denied (7.6)", "[text-openers]")
{
    CHECK(LaunchCreationFlags(true) == (0x00000010u | 0x01000000u));   // CREATE_NEW_CONSOLE | CREATE_BREAKAWAY_FROM_JOB
    CHECK(LaunchCreationFlags(false) == 0x00000010u);
    CHECK(RetryWithoutBreakaway(5));                                     // ERROR_ACCESS_DENIED: the job forbids breakaway
    CHECK_FALSE(RetryWithoutBreakaway(2));
    CHECK_FALSE(RetryWithoutBreakaway(740));
}

TEST_CASE("Launch window: production leaves STARTUPINFO's show state alone; hideWindow creates the console hidden", "[text-openers]")
{
    // Controller ruling (TE7-5, 11-18): production keeps the default
    // STARTUPINFOW (dwFlags 0 -> the new console shows, for nvim/wt); only a
    // caller that sets hideWindow (the [witness] below) gets
    // STARTF_USESHOWWINDOW (0x1) with wShowWindow SW_HIDE (0).
    const LaunchStartupWindow shown = StartupWindowFor(LaunchOptions{});
    CHECK(shown.flags == 0u);
    CHECK(shown.showWindow == 0u);
    CHECK_FALSE(LaunchOptions{}.hideWindow);   // the default a production caller gets

    const LaunchStartupWindow hidden = StartupWindowFor(LaunchOptions{ .hideWindow = true });
    CHECK(hidden.flags == 0x00000001u);   // STARTF_USESHOWWINDOW
    CHECK(hidden.showWindow == 0u);       // SW_HIDE
#ifdef _WIN32
    CHECK(hidden.flags == static_cast<std::uint32_t>(STARTF_USESHOWWINDOW));
    CHECK(hidden.showWindow == static_cast<std::uint16_t>(SW_HIDE));
#endif
}

#ifdef _WIN32
TEST_CASE("ProgramFileExists and ResolveProgram see a Store app's execution alias (7.1)", "[text-openers]")
{
    // A real alias on this machine: the first *.exe under %LOCALAPPDATA%\Microsoft\WindowsApps
    // whose attributes carry FILE_ATTRIBUTE_REPARSE_POINT (wt.exe, winget.exe, python.exe, ...).
    const char* local = std::getenv("LOCALAPPDATA");
    if (!local || !*local)
        SKIP("LOCALAPPDATA is not set");
    const fs::path apps = fs::path(Utf8ToWide(local)) / L"Microsoft" / L"WindowsApps";
    fs::path alias;
    std::error_code ec;
    for (fs::directory_iterator it(apps, ec), end; !ec && it != end; it.increment(ec))
    {
        std::wstring ext = it->path().extension().wstring();
        for (wchar_t& c : ext)
            c = static_cast<wchar_t>(std::towlower(static_cast<wint_t>(c)));
        const DWORD attrs = ::GetFileAttributesW(it->path().c_str());
        if (ext == L".exe" && attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_REPARSE_POINT) != 0)
        {
            alias = it->path();
            break;
        }
    }
    if (alias.empty())
        SKIP("no App Execution Alias under " << PathUtf8(apps) << " on this machine");
    INFO(PathUtf8(alias) << "  (std::filesystem::is_regular_file says " << fs::is_regular_file(alias, ec) << ")");
    CHECK(ProgramFileExists(alias));
    CHECK(ResolveProgram(PathUtf8(alias), "") == alias.lexically_normal());
    const fs::path bare = ResolveProgram(PathUtf8(alias.stem()), PathUtf8(apps));
    REQUIRE_FALSE(bare.empty());
    CHECK(_wcsicmp(bare.filename().c_str(), alias.filename().c_str()) == 0);
}
#endif

TEST_CASE("LaunchCustomEditor refuses what it cannot launch safely, with words", "[text-openers]")
{
    Arcane::Test::TempDir dir("openers_refuse");
    { std::ofstream(dir.path / "x.cmd") << "@echo off"; }
    { std::ofstream(dir.path / "tool.exe") << "MZ"; }   // an existing "program" on every platform (R3-10)
    TemplateContext c;
    c.file = dir.path / "a.txt";

    LaunchResult r = LaunchCustomEditor(CustomEditor{ "b", "B", PathUtf8(dir.path / "x.cmd"), "" }, c);
    CHECK(r.error == LaunchError::BatchFileRefused);
    CHECK(r.message.find("cmd.exe") != std::string::npos);

#ifdef _WIN32
    // D-R6: Win32 drops the trailing dot (and space), so these run x.cmd -- refused the same way.
    // (Windows only, R3-10: elsewhere "x.cmd." is another, missing, file.)
    r = LaunchCustomEditor(CustomEditor{ "b2", "B2", PathUtf8(dir.path / "x.cmd") + ".", "" }, c);
    CHECK(r.error == LaunchError::BatchFileRefused);
    r = LaunchCustomEditor(CustomEditor{ "b3", "B3", PathUtf8(dir.path / "x.cmd") + ". .", "" }, c);
    CHECK(r.error == LaunchError::BatchFileRefused);
#endif

    r = LaunchCustomEditor(CustomEditor{ "m", "M", PathUtf8(dir.path / "missing.exe"), "" }, c);
    CHECK(r.error == LaunchError::ProgramNotFound);
    CHECK(r.message == "'" + PathUtf8(dir.path / "missing.exe") + "' was not found (not an existing file, and not on PATH)");

    r = LaunchCustomEditor(CustomEditor{ "t", "T", PathUtf8(dir.path / "tool.exe"), "{nope}" }, c);   // the template fails before any launch
    CHECK(r.error == LaunchError::TemplateError);

    r = LaunchCustomEditor(CustomEditor{ "e", "E", "   ", "" }, c);
    CHECK(r.error == LaunchError::NoProgram);
}

#ifdef _WIN32
TEST_CASE("LaunchCustomEditor runs the program with exactly the expanded argv", "[text-openers][witness]")
{
    Arcane::Test::TempDir dir("openers_launch");
    const fs::path record = dir.path / "argv record.txt";
    const fs::path file = dir.path / "My File.lua";
    { std::ofstream(file) << "print(1)\n"; }
    const CustomEditor fixture{ "fixture", "Fixture", PathUtf8(FixtureExe()),
                                "--record \"" + PathUtf8(record) + "\" -g \"{file}:{line}:{col}\" {project}" };
    TemplateContext c;
    c.file = file;
    c.line = 12;
    c.column = 3;
    c.project = dir.path;
    // hideWindow: the fixture is a console program and CREATE_NEW_CONSOLE
    // would show its console on the desk; hidden, it opens no window.
    const LaunchResult r = LaunchCustomEditor(fixture, c, LaunchOptions{ .hideWindow = true });
    INFO(r.message);
    REQUIRE(r.Ok());
    CHECK(r.processId != 0u);
    const std::vector<std::string> lines = WaitForRecord(record);
    REQUIRE(lines.size() == 4);
    CHECK(lines[0] == "ARG:0:-g");
    CHECK(lines[1] == "ARG:1:" + PathUtf8(file) + ":12:3");
    CHECK(lines[2] == "ARG:2:" + PathUtf8(dir.path));
    CHECK(lines[3] == "CWD:" + PathUtf8(dir.path));   // the project root is the working directory
}
#endif
