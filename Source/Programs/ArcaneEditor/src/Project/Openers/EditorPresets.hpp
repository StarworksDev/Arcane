#pragma once

// Detected presets for custom program openers (text editor spec s5.6
// "Presets"): Visual Studio Code, Sublime Text, Notepad++, JetBrains Rider,
// CLion and Neovim in Windows Terminal, each with the spec's argument
// template. Detection READS the registry's App Paths and uninstall keys and
// PATH through an injectable InstalledAppProbe (EditorPresetsTest fakes it);
// a preset whose program file is not there is not offered. Nothing here
// writes the registry or touches file associations (OpenersGuardTest).
// Limitation: Windows Terminal splits its command line on ';', so a {file}
// containing ';' breaks the nvim-wt preset.

#include "Project/Openers/CustomEditors.hpp"

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace Arcane::Editor::Openers
{
    struct UninstallEntry
    {
        std::wstring displayName;       // "Microsoft Visual Studio Code (User)"
        std::wstring installLocation;   // may be empty
        std::wstring displayIcon;       // "\"C:\\...\\app.exe\",0" -- may be empty
    };

    class InstalledAppProbe
    {
    public:
        virtual ~InstalledAppProbe() = default;
        // ...\CurrentVersion\App Paths\<exeName>, default value: HKCU, then HKLM (64-bit, then 32-bit view).
        [[nodiscard]] virtual std::optional<std::filesystem::path> AppPath(std::wstring_view exeName) const = 0;
        // Every ...\CurrentVersion\Uninstall\* subkey with a DisplayName: HKLM 64-bit, HKLM 32-bit, HKCU.
        [[nodiscard]] virtual std::vector<UninstallEntry> UninstallEntries() const = 0;
        // <dir>\<exeName> for the first PATH directory that holds it.
        [[nodiscard]] virtual std::optional<std::filesystem::path> OnPath(std::wstring_view exeName) const = 0;
        [[nodiscard]] virtual bool IsFile(const std::filesystem::path& path) const = 0;
    };

    // This machine: RegOpenKeyExW(KEY_READ | view) / RegEnumKeyExW /
    // RegGetValueW (REG_EXPAND_SZ expanded with ExpandEnvironmentStringsW),
    // and TE7-5's ResolveProgram / ProgramFileExists over the process PATH --
    // GetFileAttributesW, so a Store execution alias (WindowsApps\wt.exe)
    // counts as the file it is. Read-only.
    class WindowsInstalledAppProbe final : public InstalledAppProbe
    {
    public:
        [[nodiscard]] std::optional<std::filesystem::path> AppPath(std::wstring_view exeName) const override;
        [[nodiscard]] std::vector<UninstallEntry> UninstallEntries() const override;
        [[nodiscard]] std::optional<std::filesystem::path> OnPath(std::wstring_view exeName) const override;
        [[nodiscard]] bool IsFile(const std::filesystem::path& path) const override;
    };

    struct DetectedEditor
    {
        CustomEditor editor;   // ready for editor.files.customEditors
        std::string  foundBy;  // "App Paths" / "installed: <DisplayName>" / "PATH"
    };

    // In preset order (vscode, sublime, notepadpp, rider, clion, nvim-wt); each at most once.
    [[nodiscard]] std::vector<DetectedEditor> DetectInstalledEditors(const InstalledAppProbe& probe);
    // The ids DetectInstalledEditors can produce, in that order (== PresetIds(), TE7-1).
    [[nodiscard]] std::vector<std::string_view> DetectablePresetIds();
    // "\"C:\\x\\a.exe\",0" / "C:\\x\\a.exe,0" / "C:\\x\\a.exe" -> C:\x\a.exe; not an .exe -> empty.
    [[nodiscard]] std::filesystem::path ExeFromDisplayIcon(std::wstring_view displayIcon);
    // A literal for an argument template: { -> {{ and } -> }} (a path is never a placeholder).
    [[nodiscard]] std::string EscapeTemplateLiteral(std::string_view text);
}
