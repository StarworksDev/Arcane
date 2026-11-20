#include "Settings/FileOpenerSettings.hpp"

#include "Settings/SettingsEdit.hpp"   // RungSource
#include "Settings/SettingsHost.hpp"   // NoteSettingEdited

#include <Arcane/Config/PreferenceScope.hpp>
#include <Arcane/Config/Settings.hpp>
#include <Arcane/Reflection.hpp>

namespace Arcane::Editor
{
    ARC_REFLECT_TYPE(FileOpenerSettings)
        ARC_REFLECT_TYPE_ATTR(Settings, "editor.files", SettingScope::PreferencesProject, ApplyMode::Live, Audience::Editor,
                              "Editor/Files/Open With")   // kOpenWithPageCategory
        ARC_REFLECT_FIELD(FileOpenerSettings, openWith)
            ARC_REFLECT_ATTR(DisplayName, "Open with (raw)") ARC_REFLECT_ATTR(Flags, CVarFlags::Hidden)
            ARC_REFLECT_ATTR(Keywords, "opener open file type association extension visual studio external editor vscode")
            ARC_REFLECT_ATTR(Tooltip, "Who opens each file type: .ext=opener;... plus the group keys source (C and C++), "
                                      "text and asset (files with an Arcane editor). Openers: arcaneText, visualStudio, "
                                      "systemDefault, dedicated, custom:<id>. A project's own config may use only the "
                                      "first four. Edit it on the Open With page.")
        ARC_REFLECT_FIELD(FileOpenerSettings, customEditors)
            ARC_REFLECT_ATTR(Scope, SettingScope::PreferencesMachine)   // D-R6: programs are machine-wide only
            ARC_REFLECT_ATTR(DisplayName, "Custom programs (raw)")
            ARC_REFLECT_ATTR(Flags, CVarFlags::Hidden | CVarFlags::LaunchesProgram)   // S7-SEC: no rung inside a project sets it
            ARC_REFLECT_ATTR(Keywords, "custom program external editor command line arguments vscode sublime notepad++ rider clion neovim")
            ARC_REFLECT_ATTR(Tooltip, "Your own programs as a JSON array of {id, name, exe, args}. args may use {file}, "
                                      "{line}, {col}, {project} and {solution}. Machine-wide only: a project's config "
                                      "cannot add programs. Edit them on the Open With page.")
    ARC_END_REFLECT_TYPE()

    ARC_SETTINGS(FileOpenerSettings);

    namespace
    {
        const std::string kOpenWithName = "editor.files.openWith";
        const std::string kCustomEditorsName = "editor.files.customEditors";

        std::string StringOf(const Arcane::CVarValue& v)
        {
            return v.type == Arcane::CVarType::String ? v.AsString() : std::string();
        }

        // Where a refused value or a winning rung came from, in the words of a Problems row or a note.
        std::string RungLabel(Arcane::SetBy rung, std::string_view module)
        {
            switch (rung)
            {
                case Arcane::SetBy::Default:      return "the default";
                case Arcane::SetBy::EngineConfig: return "the engine's config";
                case Arcane::SetBy::Plugin:       return "the plugin config of '" + std::string(module) + "'";
                case Arcane::SetBy::Project:      return "the project's config (Config/)";
                case Arcane::SetBy::EditorUser:   return "your All projects Preferences";
                case Arcane::SetBy::User:         return "this project's Saved/Config (This project)";
                case Arcane::SetBy::CommandLine:  return "the command line (--set)";
                case Arcane::SetBy::Code:         return "code";
                case Arcane::SetBy::Console:      return "the console";
            }
            return "an unknown rung";
        }
    }

    bool MayNamePrograms(Arcane::SetBy rung) noexcept
    {
        // The registry's own rule (settings S7-SEC), so the reader can never disagree with it.
        return Arcane::RungRefusal(Arcane::CVarFlags::LaunchesProgram, Arcane::SettingScope::PreferencesMachine, rung)
            == Arcane::CVarRungRefusal::None;
    }

    bool MayChooseCustomOpeners(Arcane::SetBy rung) noexcept
    {
        return rung != Arcane::SetBy::Project && rung != Arcane::SetBy::Plugin;
    }

    FilesSettingsSnapshot ReadFilesSettings(const Arcane::CVarRegistry& registry)
    {
        FilesSettingsSnapshot out;
        out.openWithText = std::string(Openers::kDefaultOpenWith);
        std::string openWithModule;
        if (const std::optional<Arcane::CVarExplain> e = registry.Explain(kOpenWithName); e && !e->history.empty())
        {
            const Arcane::CVarHistoryRecord& winner = e->history.back();   // weakest rung first: the back wins
            out.openWithText = StringOf(winner.value);
            out.openWithRung = winner.by;
            openWithModule = winner.module;
        }
        for (Openers::OpenWithEntry& entry : Openers::ParseOpenWith(out.openWithText))
        {
            if (entry.opener.kind == Openers::OpenerKind::Custom && !MayChooseCustomOpeners(out.openWithRung))
            {
                const std::string head = "editor.files.openWith: '" + entry.key + "=" + Openers::FormatOpenerId(entry.opener) +
                                         "' from " + RungLabel(out.openWithRung, openWithModule) + " is ignored: ";
                out.refusals.push_back(Openers::IsPresetId(entry.opener.custom)
                    ? head + "it names the detected program '" + entry.opener.custom +
                          "', and a project may choose only arcaneText, visualStudio, systemDefault or dedicated"
                    : head + "a project may choose only arcaneText, visualStudio, systemDefault or dedicated; "
                             "custom programs are assigned in your own Preferences");
                continue;
            }
            out.openWith.push_back(std::move(entry));
        }

        if (const std::optional<Arcane::CVarExplain> e = registry.Explain(kCustomEditorsName))
        {
            bool chosen = false;
            for (auto it = e->history.rbegin(); it != e->history.rend(); ++it)   // strongest first
            {
                if (!MayNamePrograms(it->by))
                {
                    out.refusals.push_back("editor.files.customEditors from " + RungLabel(it->by, it->module) +
                                           " is ignored: custom programs come only from your machine-wide Preferences (All projects)");
                    continue;
                }
                if (!chosen)
                {
                    out.customEditorsText = StringOf(it->value);
                    out.customEditorsRung = it->by;
                    chosen = true;
                }
            }
        }
        Openers::CustomEditorList list = Openers::ParseCustomEditors(out.customEditorsText);
        out.customEditors = std::move(list.editors);
        out.customEditorsProblems = std::move(list.problems);
        return out;
    }

    FilesSettingsSnapshot ReadFilesSettings()
    {
        return ReadFilesSettings(Arcane::CVarRegistry::Get());
    }

    std::vector<Openers::OpenWithEntry> CurrentOpenWith()
    {
        return ReadFilesSettings().openWith;
    }

    std::vector<Openers::CustomEditor> CurrentCustomEditors()
    {
        return ReadFilesSettings().customEditors;
    }

    bool WriteFilesSetting(std::string_view field, std::string value, std::string* note)
    {
        if (note)
            note->clear();
        Arcane::CVarRegistry& reg = Arcane::CVarRegistry::Get();
        const std::string name = "editor.files." + std::string(field);
        const Arcane::CVarHandle handle = reg.Find(name);
        if (handle.IsStale())
            return false;
        const bool machineOnly = name == kCustomEditorsName;   // D-R6: never This project
        const Arcane::SetBy rung = machineOnly
            ? Arcane::SetBy::EditorUser
            : Arcane::PreferenceRung(Arcane::SettingScope::PreferencesProject, Arcane::PreferenceTargetOf(reg, name));
        const Arcane::SetResult r = machineOnly
            ? reg.Set(handle, Arcane::CVarValue::String(value), Arcane::SetBy::EditorUser, RungSource(Arcane::SetBy::EditorUser),
                      Arcane::CVarContext::Editor)
            : Arcane::EditPreference(reg, name, Arcane::CVarValue::String(value));
        // RefusedWeaker is a save (finding 7.3): the value is recorded on its
        // rung and decides once the stronger rung is cleared.
        if (r != Arcane::SetResult::Applied && r != Arcane::SetResult::RefusedWeaker)
            return false;
        NoteSettingEdited(rung, name);
        reg.Publish();
        if (note)
        {
            const FilesSettingsSnapshot now = ReadFilesSettings(reg);
            const std::string& effective = machineOnly ? now.customEditorsText : now.openWithText;
            if (effective != value)
            {
                const Arcane::SetBy winner = machineOnly ? now.customEditorsRung : now.openWithRung;
                *note = "Saved; it takes effect once " + RungLabel(winner, {}) + "'s value for " + name +
                        " is cleared (Clear override on the row).";
            }
        }
        return true;
    }

    bool SetOpenerFor(std::string_view key, const std::optional<Openers::OpenerId>& opener, std::string* note)
    {
        if (opener && opener->kind == Openers::OpenerKind::Custom && !Openers::IsValidCustomId(opener->custom))
        {
            if (note)
                *note = "Not saved: invalid custom program id '" + opener->custom + "'.";
            return false;   // nothing is written: no User/EditorUser layer is materialised
        }
        if (!Openers::IsValidOpenWithKey(key))
        {
            if (note)
                *note = "Not saved: " + std::string(key) + " is not a valid file type key";
            return false;   // nothing is written
        }
        if (note)
            note->clear();
        return WriteFilesSetting("openWith", Openers::SetOpenWith(Openers::FormatOpenWith(CurrentOpenWith()), key, opener), note);
    }

    bool SetCustomEditors(std::span<const Openers::CustomEditor> editors, std::string* note)
    {
        return WriteFilesSetting("customEditors", Openers::FormatCustomEditors(editors), note);
    }
}
