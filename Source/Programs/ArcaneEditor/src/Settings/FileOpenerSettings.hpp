#pragma once

// editor.files.* (text editor spec s5.6, D15): who opens what. Two string
// settings, because the settings system has no map or list type
// (Arcane/Config/CVarTypes.hpp): openWith is "key=opener;..."
// (Openers::ParseOpenWith) and customEditors a JSON array
// (Openers::ParseCustomEditors). Both rows are Hidden -- Preferences >
// Editor > Files > Open With (OpenWithPage) is their editor; Show advanced
// reveals the raw text.
//
// A project's settings can never name a program (plan rev 2 D-R6):
// - customEditors is PreferencesMachine and CVarFlags::LaunchesProgram
//   (settings S7-SEC): the registry refuses it from the EngineConfig,
//   Plugin, Project and User rungs (Set -> Denied; a config file's key is
//   reported, never applied). ReadFilesSettings keeps the same rule as
//   defence in depth: it takes the list only from a rung that MayNamePrograms.
// - openWith is PreferencesProject. A winning value from the Project or a
//   Plugin rung keeps only the built-in openers; its custom:<id> entries (a
//   detected preset's id included) are ignored with a refusal.
// FileOpener publishes the refusals as Problems rows (TE7-8). Every reader
// of these settings goes through ReadFilesSettings / Current*, never the raw
// Settings<FileOpenerSettings>() strings.

#include "Project/Openers/CustomEditors.hpp"
#include "Project/Openers/OpenerId.hpp"

#include <Arcane/Config/CVarRegistry.hpp>

#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace Arcane::Editor
{
    // The Preferences node the page and both rows share (under the Editor
    // root: SettingsModel's fixed roots would file a bare "Files" under Engine).
    inline constexpr std::string_view kOpenWithPageCategory = "Editor/Files/Open With";

    struct FileOpenerSettings
    {
        std::string openWith = std::string(Openers::kDefaultOpenWith);
        std::string customEditors = "[]";
    };

    // A value on `rung` may define programs (customEditors): exactly the
    // registry's S7-SEC rule for a LaunchesProgram, PreferencesMachine cvar --
    // Default, EditorUser, CommandLine, Code, Console. EngineConfig, Plugin,
    // Project and User are refused (the registry refuses them first).
    [[nodiscard]] bool MayNamePrograms(Arcane::SetBy rung) noexcept;
    // A value on `rung` may map files to custom:<id> openers (openWith):
    // every rung but Project and Plugin (a project's committed config).
    [[nodiscard]] bool MayChooseCustomOpeners(Arcane::SetBy rung) noexcept;

    struct FilesSettingsSnapshot
    {
        std::string openWithText;                          // the winning editor.files.openWith value (any rung)
        Arcane::SetBy openWithRung = Arcane::SetBy::Default;
        std::vector<Openers::OpenWithEntry> openWith;      // its entries; from Project/Plugin: built-in openers only
        std::string customEditorsText = "[]";              // the newest value on a rung that MayNamePrograms
        Arcane::SetBy customEditorsRung = Arcane::SetBy::Default;
        std::vector<Openers::CustomEditor> customEditors;  // ParseCustomEditors(customEditorsText).editors
        std::vector<std::string> customEditorsProblems;    // ... and its problems
        std::vector<std::string> refusals;                 // D-R6: one line per ignored entry or value
    };

    // The trusted view of editor.files.* (D-R6), read from the registry's
    // per-rung history (the pending store: a write is visible before Publish).
    [[nodiscard]] FilesSettingsSnapshot ReadFilesSettings(const Arcane::CVarRegistry& registry);
    [[nodiscard]] FilesSettingsSnapshot ReadFilesSettings();   // CVarRegistry::Get()

    // ReadFilesSettings().openWith / .customEditors.
    [[nodiscard]] std::vector<Openers::OpenWithEntry> CurrentOpenWith();
    [[nodiscard]] std::vector<Openers::CustomEditor> CurrentCustomEditors();

    // editor.files.<field>: openWith on the rung a Preferences edit of it
    // belongs to (EditPreference: This project by default, All projects once
    // the row's switch says so), customEditors always on EditorUser (D-R6);
    // then NoteSettingEdited (the debounced archive) and Publish. A write a
    // stronger rung outranks (RefusedWeaker) is saved and returns true, with
    // `note` saying what still decides (finding 7.3); `note` is cleared
    // otherwise. False when the name is unknown or the registry refused it.
    bool WriteFilesSetting(std::string_view field, std::string value, std::string* note = nullptr);
    // "Always use this for .ext" / the Open With page: map one key (nullopt
    // removes it), starting from the TRUSTED entries -- a refused project
    // entry is never copied into the user's value.
    bool SetOpenerFor(std::string_view key, const std::optional<Openers::OpenerId>& opener, std::string* note = nullptr);
    bool SetCustomEditors(std::span<const Openers::CustomEditor> editors, std::string* note = nullptr);
}
