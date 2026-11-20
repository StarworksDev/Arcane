#pragma once

// Preferences > Editor > Files > Open With (text editor spec s5.6
// "Choosing"): who opens each kind of file, and the user's own programs.
// The page edits editor.files.openWith / editor.files.customEditors through
// WriteFilesSetting (the row's All projects / This project switch, the
// archive, Publish); both rows are Hidden, so this page is their editor.
// The pure halves (rows, choices, list edits, the preview context) are
// [settings-ui]-tested; DrawOpenWithPage draws them.

#include "Project/Openers/CommandTemplate.hpp"
#include "Project/Openers/CustomEditors.hpp"
#include "Project/Openers/EditorPresets.hpp"
#include "Project/Openers/OpenerId.hpp"
#include "Settings/FileOpenerSettings.hpp"   // FilesSettingsSnapshot

#include <filesystem>
#include <functional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace Arcane::Editor
{
    struct OpenWithPageState
    {
        std::function<void()> requestBrowseExe;                                    // EditorApp: the OS picker -> DialogInbox::openWithExe
        std::function<std::vector<Openers::DetectedEditor>()> detect;              // EditorApp: DetectInstalledEditors(WindowsInstalledAppProbe)
        std::function<bool(const std::filesystem::path&)> hasDedicatedEditor;      // EditorApp: DocumentHost::HasDedicatedFactory (TE2-19)
        std::function<std::filesystem::path()> projectRoot;                        // the preview's {project}
        std::function<std::filesystem::path()> solution;                           // the preview's {solution}
        std::vector<Openers::DetectedEditor> detected;
        bool detectRan = false;
        std::string lastNote;                  // the last write's refusal / "outranked" note, drawn in the warning colour
        std::string browseFor;                 // the custom id the pending Browse... answers
        char newExtension[32] = {};
    };

    struct OpenWithRow
    {
        std::string key;              // "source" / "text" / "asset" / ".ext"
        std::string label;
        Openers::OpenerId opener;     // the entry's opener, or the group's built-in default
        bool isGroup = false;
        bool explicitEntry = false;   // the map holds this key
    };

    // The three groups (always shown), then the extension entries sorted by key.
    [[nodiscard]] std::vector<OpenWithRow> OpenWithRows(std::string_view openWith);
    // Arcane editor (when offered), Arcane Text Editor, Visual Studio, System default, then each custom program.
    [[nodiscard]] std::vector<Openers::OpenerId> OpenerChoices(bool offerDedicated, std::span<const Openers::CustomEditor> customs);
    [[nodiscard]] std::string OpenerLabel(const Openers::OpenerId& id, std::span<const Openers::CustomEditor> customs);

    struct FilesSettingsText
    {
        std::string openWith;
        std::string customEditors;
    };
    // What the page shows and edits from: the TRUSTED openWith entries (a
    // project's refused custom / preset entries left out, D-R6) and the
    // machine-wide program list.
    [[nodiscard]] FilesSettingsText PageSettingsText(const FilesSettingsSnapshot& snapshot);
    // Drops the program and every openWith entry naming it.
    [[nodiscard]] FilesSettingsText RemoveCustomEditor(const FilesSettingsText& in, std::string_view id);
    // Appends `editor` unless its id is already there.
    [[nodiscard]] FilesSettingsText AddCustomEditor(const FilesSettingsText& in, const Openers::CustomEditor& editor);
    // <projectRoot or C:\Project>\Source\Example.cpp, line 42, column 7.
    [[nodiscard]] Openers::TemplateContext PreviewContext(const std::filesystem::path& projectRoot,
                                                          const std::filesystem::path& solution);
    // The Browse... answer: set the exe of the entry `state.browseFor` names. False when it is gone,
    // or when the save was refused or outranked (the note is in state.lastNote).
    bool ApplyBrowsedProgram(OpenWithPageState& state, const std::string& exePath);

    // Every page write goes through these: the registry's refusal or "a stronger
    // rung still decides" note lands in state.lastNote. True only when the write
    // took with no note.
    bool WritePageSetting(OpenWithPageState& state, std::string_view field, std::string value);
    bool WritePageEditors(OpenWithPageState& state, std::span<const Openers::CustomEditor> editors);
    // Drops the openWith entries naming `id`, then (only if that took cleanly) the program.
    bool RemoveProgram(OpenWithPageState& state, const FilesSettingsText& text, std::string_view id);

    void DrawOpenWithPage(void* user);   // user = OpenWithPageState*
}
