// TE7-7: detected presets (text editor spec s5.6). The detection rules run
// against a fake registry/PATH; one smoke case reads the real machine.
#include <catch2/catch_test_macros.hpp>

#include "Project/Openers/CommandTemplate.hpp"
#include "Project/Openers/EditorPresets.hpp"
#include "Project/Openers/OpenerId.hpp"        // PresetIds
#include "Project/Openers/ProgramLaunch.hpp"   // ProgramFileExists

#include <cwctype>
#include <filesystem>
#include <map>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace fs = std::filesystem;
using namespace Arcane::Editor::Openers;

namespace
{
    struct FakeProbe final : InstalledAppProbe
    {
        std::map<std::wstring, fs::path> appPaths, onPath;
        std::vector<UninstallEntry> installs;
        std::set<std::wstring> files;

        static std::wstring Key(const fs::path& p)
        {
            std::wstring s = p.lexically_normal().wstring();
            for (wchar_t& c : s)
                c = static_cast<wchar_t>(std::towlower(static_cast<wint_t>(c)));
            return s;
        }
        void AddFile(const fs::path& p) { files.insert(Key(p)); }

        std::optional<fs::path> AppPath(std::wstring_view n) const override
        {
            const auto it = appPaths.find(std::wstring(n));
            return it == appPaths.end() ? std::nullopt : std::optional<fs::path>(it->second);
        }
        std::vector<UninstallEntry> UninstallEntries() const override { return installs; }
        std::optional<fs::path> OnPath(std::wstring_view n) const override
        {
            const auto it = onPath.find(std::wstring(n));
            return it == onPath.end() ? std::nullopt : std::optional<fs::path>(it->second);
        }
        bool IsFile(const fs::path& p) const override { return files.contains(Key(p)); }
    };
}

TEST_CASE("Presets: an empty machine offers nothing", "[text-openers]")
{
    const FakeProbe probe;
    CHECK(DetectInstalledEditors(probe).empty());
}

// The fake machine below speaks Windows paths ("C:\...\Code.exe"), which
// std::filesystem splits on '\' only on Windows: these cases are Windows-only
// (R3-10; preset detection is a Windows feature in v1).
#ifdef _WIN32
TEST_CASE("Presets: Visual Studio Code from its uninstall key, with the -g template", "[text-openers]")
{
    FakeProbe probe;
    probe.installs.push_back({ L"Microsoft Visual Studio Code (User)", L"C:\\Users\\me\\AppData\\Local\\Programs\\Microsoft VS Code\\", L"" });
    probe.AddFile(L"C:\\Users\\me\\AppData\\Local\\Programs\\Microsoft VS Code\\Code.exe");
    const std::vector<DetectedEditor> found = DetectInstalledEditors(probe);
    REQUIRE(found.size() == 1);
    CHECK(found[0].editor == CustomEditor{ "vscode", "Visual Studio Code",
                                           "C:\\Users\\me\\AppData\\Local\\Programs\\Microsoft VS Code\\Code.exe",
                                           "-g \"{file}:{line}:{col}\"" });
    CHECK(found[0].foundBy == "installed: Microsoft Visual Studio Code (User)");
}

TEST_CASE("Presets: Visual Studio Code from the code.cmd shim on PATH", "[text-openers]")
{
    FakeProbe probe;
    probe.onPath[L"code.cmd"] = L"D:\\Tools\\VSCode\\bin\\code.cmd";
    probe.AddFile(L"D:\\Tools\\VSCode\\Code.exe");
    const std::vector<DetectedEditor> found = DetectInstalledEditors(probe);
    REQUIRE(found.size() == 1);
    CHECK(found[0].editor.exe == "D:\\Tools\\VSCode\\Code.exe");
    CHECK(found[0].foundBy == "PATH");
}

TEST_CASE("Presets: Sublime Text via App Paths prefers subl.exe beside sublime_text.exe", "[text-openers]")
{
    FakeProbe probe;
    probe.appPaths[L"sublime_text.exe"] = L"C:\\Program Files\\Sublime Text\\sublime_text.exe";
    probe.AddFile(L"C:\\Program Files\\Sublime Text\\sublime_text.exe");
    probe.AddFile(L"C:\\Program Files\\Sublime Text\\subl.exe");
    const std::vector<DetectedEditor> found = DetectInstalledEditors(probe);
    REQUIRE(found.size() == 1);
    CHECK(found[0].editor == CustomEditor{ "sublime", "Sublime Text", "C:\\Program Files\\Sublime Text\\subl.exe",
                                           "\"{file}:{line}:{col}\"" });
    CHECK(found[0].foundBy == "App Paths");
}

TEST_CASE("Presets: Notepad++ from DisplayIcon when InstallLocation is empty", "[text-openers]")
{
    FakeProbe probe;
    probe.installs.push_back({ L"Notepad++ (64-bit x64)", L"", L"\"C:\\Program Files\\Notepad++\\notepad++.exe\",0" });
    probe.AddFile(L"C:\\Program Files\\Notepad++\\notepad++.exe");
    const std::vector<DetectedEditor> found = DetectInstalledEditors(probe);
    REQUIRE(found.size() == 1);
    CHECK(found[0].editor == CustomEditor{ "notepadpp", "Notepad++", "C:\\Program Files\\Notepad++\\notepad++.exe",
                                           "-n{line} -c{col} \"{file}\"" });
}

TEST_CASE("Presets: Rider and CLion are offered only when their exe exists", "[text-openers]")
{
    FakeProbe probe;
    probe.installs.push_back({ L"JetBrains Rider 2025.2.1", L"C:\\Program Files\\JetBrains\\JetBrains Rider 2025.2.1", L"" });
    probe.installs.push_back({ L"CLion 2025.2", L"C:\\Program Files\\JetBrains\\CLion 2025.2", L"" });
    probe.AddFile(L"C:\\Program Files\\JetBrains\\JetBrains Rider 2025.2.1\\bin\\rider64.exe");
    const std::vector<DetectedEditor> found = DetectInstalledEditors(probe);
    REQUIRE(found.size() == 1);
    CHECK(found[0].editor == CustomEditor{ "rider", "JetBrains Rider",
                                           "C:\\Program Files\\JetBrains\\JetBrains Rider 2025.2.1\\bin\\rider64.exe",
                                           "--line {line} --column {col} \"{file}\"" });
}

TEST_CASE("Presets: Neovim in Windows Terminal needs both programs", "[text-openers]")
{
    FakeProbe probe;
    probe.onPath[L"nvim.exe"] = L"C:\\nvim\\bin\\nvim.exe";
    probe.AddFile(L"C:\\nvim\\bin\\nvim.exe");
    CHECK(DetectInstalledEditors(probe).empty());   // no Windows Terminal

    const fs::path wt = L"C:\\Users\\me\\AppData\\Local\\Microsoft\\WindowsApps\\wt.exe";
    probe.onPath[L"wt.exe"] = wt;
    probe.AddFile(wt);
    std::vector<DetectedEditor> found = DetectInstalledEditors(probe);
    REQUIRE(found.size() == 1);
    CHECK(found[0].editor == CustomEditor{ "nvim-wt", "Neovim (Windows Terminal)", PathUtf8(wt), "nvim +{line} \"{file}\"" });

    // Installed but not on PATH: its absolute path goes into the template, quoted.
    probe.onPath.erase(L"nvim.exe");
    probe.installs.push_back({ L"Neovim", L"C:\\Program Files\\Neovim\\", L"" });
    probe.AddFile(L"C:\\Program Files\\Neovim\\bin\\nvim.exe");
    found = DetectInstalledEditors(probe);
    REQUIRE(found.size() == 1);
    CHECK(found[0].editor.args == "\"C:\\Program Files\\Neovim\\bin\\nvim.exe\" +{line} \"{file}\"");
    CHECK(found[0].foundBy == "installed: Neovim");
}

#endif   // _WIN32: the fake-machine cases

TEST_CASE("Presets: the detector's ids are TE7-1's PresetIds, the list D-R6's refusal names", "[text-openers]")
{
    CHECK(DetectablePresetIds() == PresetIds());
}

#ifdef _WIN32   // Windows paths, as above (R3-10)
TEST_CASE("Presets: Neovim in Windows Terminal through the Store wt.exe alias on PATH (7.1)", "[text-openers]")
{
    // The fake probe answers like the real one now does for an App Execution
    // Alias: OnPath finds WindowsApps\wt.exe and IsFile says yes.
    FakeProbe probe;
    const fs::path wt = L"C:\\Users\\me\\AppData\\Local\\Microsoft\\WindowsApps\\wt.exe";
    probe.onPath[L"wt.exe"] = wt;
    probe.AddFile(wt);
    probe.onPath[L"nvim.exe"] = L"C:\\Program Files\\Neovim\\bin\\nvim.exe";
    probe.AddFile(L"C:\\Program Files\\Neovim\\bin\\nvim.exe");
    const std::vector<DetectedEditor> found = DetectInstalledEditors(probe);
    REQUIRE(found.size() == 1);
    CHECK(found[0].editor.id == "nvim-wt");
    CHECK(found[0].editor.exe == PathUtf8(wt));
}

#endif

TEST_CASE("ExeFromDisplayIcon and EscapeTemplateLiteral", "[text-openers]")
{
    CHECK(ExeFromDisplayIcon(L"\"C:\\P F\\a.exe\",0") == fs::path(L"C:\\P F\\a.exe"));
    CHECK(ExeFromDisplayIcon(L"C:\\x\\a.exe,0") == fs::path(L"C:\\x\\a.exe"));
    CHECK(ExeFromDisplayIcon(L"C:\\x\\a.exe") == fs::path(L"C:\\x\\a.exe"));
    CHECK(ExeFromDisplayIcon(L"C:\\x\\a.ico").empty());
    CHECK(ExeFromDisplayIcon(L"").empty());
    CHECK(EscapeTemplateLiteral("C:\\{x}\\y") == "C:\\{{x}}\\y");
}

#ifdef _WIN32
TEST_CASE("Presets: the real registry and PATH probe reads this machine", "[text-openers]")
{
    const WindowsInstalledAppProbe probe;
    const std::optional<fs::path> cmd = probe.OnPath(L"cmd.exe");   // System32 is on every PATH
    REQUIRE(cmd.has_value());
    CHECK(probe.IsFile(*cmd));
    CHECK(probe.IsFile(*cmd) == ProgramFileExists(*cmd));           // the real probe's file test is TE7-5's
    (void)probe.UninstallEntries();   // enumerates without failing; the count is the machine's business
    for (const DetectedEditor& d : DetectInstalledEditors(probe))
    {
        INFO(d.editor.id << " via " << d.foundBy);
        CHECK(probe.IsFile(fs::path(Utf8ToWide(d.editor.exe))));
    }
}
#endif
