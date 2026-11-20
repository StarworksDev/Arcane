#include "Settings/OpenWithPage.hpp"

#include "Settings/FileOpenerSettings.hpp"
#include <Arcane/Text/Syntax/LanguageOverrides.hpp>   // Text::NormaliseExtension (TE3-3)
#include "Widgets/EditorTheme.hpp"     // Theme::kWarning
#include "Widgets/EditorWidgets.hpp"   // InputTextString

#include <Arcane/Config/Settings.hpp>

#include <imgui.h>

#include <algorithm>

namespace Arcane::Editor
{
    namespace
    {
        namespace O = Openers;

        struct GroupInfo
        {
            std::string_view key;
            const char* label;
            O::OpenerId builtIn;
        };

        std::vector<GroupInfo> Groups()
        {
            return {
                { O::kGroupSource, "C and C++ source (.c .cc .cpp .cxx .h .hh .hpp .hxx .inl)", O::BuiltInSourceOpener() },
                { O::kGroupText,   "Other text files", O::OpenerId::ArcaneText() },
                { O::kGroupAsset,  "Files with an Arcane editor (materials, sprites, meshes, ...)", O::OpenerId::Dedicated() },
            };
        }

        const O::OpenWithEntry* FindKey(std::span<const O::OpenWithEntry> entries, std::string_view key)
        {
            const auto it = std::find_if(entries.begin(), entries.end(), [&](const O::OpenWithEntry& e) { return e.key == key; });
            return it == entries.end() ? nullptr : &*it;
        }
    }

    std::vector<OpenWithRow> OpenWithRows(std::string_view openWith)
    {
        const std::vector<O::OpenWithEntry> entries = O::ParseOpenWith(openWith);
        std::vector<OpenWithRow> rows;
        for (const GroupInfo& g : Groups())
        {
            const O::OpenWithEntry* e = FindKey(entries, g.key);
            rows.push_back(OpenWithRow{ std::string(g.key), g.label, e ? e->opener : g.builtIn, true, e != nullptr });
        }
        std::vector<OpenWithRow> exts;
        for (const O::OpenWithEntry& e : entries)
            if (e.key.starts_with('.'))
                exts.push_back(OpenWithRow{ e.key, e.key, e.opener, false, true });
        std::sort(exts.begin(), exts.end(), [](const OpenWithRow& a, const OpenWithRow& b) { return a.key < b.key; });
        rows.insert(rows.end(), exts.begin(), exts.end());
        return rows;
    }

    std::vector<O::OpenerId> OpenerChoices(bool offerDedicated, std::span<const O::CustomEditor> customs)
    {
        std::vector<O::OpenerId> out;
        if (offerDedicated)
            out.push_back(O::OpenerId::Dedicated());
        out.push_back(O::OpenerId::ArcaneText());
        out.push_back(O::OpenerId::VisualStudio());
        out.push_back(O::OpenerId::SystemDefault());
        for (const O::CustomEditor& e : customs)
            out.push_back(O::OpenerId::Custom(e.id));
        return out;
    }

    std::string OpenerLabel(const O::OpenerId& id, std::span<const O::CustomEditor> customs)
    {
        if (id.kind != O::OpenerKind::Custom)
            return std::string(O::OpenerDisplayName(id.kind));
        if (const O::CustomEditor* e = O::FindCustomEditor(customs, id.custom))
            return e->name;
        return "custom:" + id.custom + " (missing)";
    }

    FilesSettingsText PageSettingsText(const FilesSettingsSnapshot& snapshot)
    {
        return FilesSettingsText{ O::FormatOpenWith(snapshot.openWith), snapshot.customEditorsText };
    }

    FilesSettingsText RemoveCustomEditor(const FilesSettingsText& in, std::string_view id)
    {
        std::vector<O::CustomEditor> list = O::ParseCustomEditors(in.customEditors).editors;
        std::erase_if(list, [&](const O::CustomEditor& e) { return e.id == id; });
        std::vector<O::OpenWithEntry> map = O::ParseOpenWith(in.openWith);
        std::erase_if(map, [&](const O::OpenWithEntry& e) { return e.opener.kind == O::OpenerKind::Custom && e.opener.custom == id; });
        return FilesSettingsText{ O::FormatOpenWith(map), O::FormatCustomEditors(list) };
    }

    FilesSettingsText AddCustomEditor(const FilesSettingsText& in, const O::CustomEditor& editor)
    {
        std::vector<O::CustomEditor> list = O::ParseCustomEditors(in.customEditors).editors;
        if (!O::FindCustomEditor(list, editor.id))
            list.push_back(editor);
        return FilesSettingsText{ in.openWith, O::FormatCustomEditors(list) };
    }

    O::TemplateContext PreviewContext(const std::filesystem::path& projectRoot, const std::filesystem::path& solution)
    {
        O::TemplateContext c;
        const std::filesystem::path root = projectRoot.empty() ? std::filesystem::path(L"C:\\Project") : projectRoot;
        c.file = root / "Source" / "Example.cpp";
        c.line = 42;
        c.column = 7;
        c.project = root;
        c.solution = solution.empty() ? root / "Project.slnx" : solution;
        return c;
    }

    bool ApplyBrowsedProgram(OpenWithPageState& state, const std::string& exePath)
    {
        // A cancelled Browse leaves browseFor set; harmless, the next Browse overwrites it.
        const std::string id = std::move(state.browseFor);
        state.browseFor.clear();
        std::vector<O::CustomEditor> list = CurrentCustomEditors();
        const auto it = std::find_if(list.begin(), list.end(), [&](const O::CustomEditor& e) { return e.id == id; });
        if (it == list.end())
        {
            state.lastNote = "That program entry no longer exists.";
            return false;
        }
        it->exe = exePath;
        return WritePageEditors(state, list);
    }

    bool WritePageSetting(OpenWithPageState& state, std::string_view field, std::string value)
    {
        std::string note;
        const bool ok = WriteFilesSetting(field, std::move(value), &note);
        if (!ok)
            state.lastNote = "Refused: editor.files." + std::string(field) + " could not be changed (the settings system rejected the write).";
        else
            state.lastNote = note;
        return ok && note.empty();
    }

    bool WritePageEditors(OpenWithPageState& state, std::span<const O::CustomEditor> editors)
    {
        std::string note;
        const bool ok = SetCustomEditors(editors, &note);
        if (!ok)
            state.lastNote = "Refused: the program list could not be changed (the settings system rejected the write).";
        else
            state.lastNote = note;
        return ok && note.empty();
    }

    bool RemoveProgram(OpenWithPageState& state, const FilesSettingsText& text, std::string_view id)
    {
        const FilesSettingsText next = RemoveCustomEditor(text, id);
        // The entries that named the program go first; the program only once
        // that took, so no custom:<id> entry is left dangling.
        // A no-op write is skipped: an outranked rung would refuse it and block the removal.
        if (next.openWith != text.openWith && !WritePageSetting(state, "openWith", next.openWith))
            return false;
        return WritePageSetting(state, "customEditors", next.customEditors);
    }

    void DrawOpenWithPage(void* user)
    {
        OpenWithPageState& st = *static_cast<OpenWithPageState*>(user);
        // The trusted view (D-R6): a project's refused entries are neither rows
        // here nor copied into an edit; the programs are the machine-wide list.
        const FilesSettingsSnapshot snap = ReadFilesSettings();
        const FilesSettingsText text = PageSettingsText(snap);
        const O::CustomEditorList customs{ snap.customEditors, snap.customEditorsProblems };

        ImGui::TextWrapped("Choose who opens each kind of file. A file already open in an Arcane text tab is always "
                           "focused there. Right-click any file for Open With to choose once. Custom programs are "
                           "yours, for every project; a project's own settings can choose only the Arcane Text "
                           "Editor, Visual Studio, the system default or an asset's editor.");

        ImGui::SeparatorText("File types");
        if (ImGui::BeginTable("##openwith_types", 3, ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_RowBg))
        {
            for (const OpenWithRow& row : OpenWithRows(text.openWith))
            {
                ImGui::TableNextRow();
                ImGui::PushID(row.key.c_str());
                ImGui::TableNextColumn();
                ImGui::TextUnformatted(row.label.c_str());
                ImGui::TableNextColumn();
                const bool offerDedicated = row.key == O::kGroupAsset ||
                    (!row.isGroup && st.hasDedicatedEditor && st.hasDedicatedEditor(O::PathFromUtf8("x" + row.key)));
                ImGui::SetNextItemWidth(-1.0f);
                if (ImGui::BeginCombo("##opener", OpenerLabel(row.opener, customs.editors).c_str()))
                {
                    for (const O::OpenerId& id : OpenerChoices(offerDedicated, customs.editors))
                        if (ImGui::Selectable(OpenerLabel(id, customs.editors).c_str(), id == row.opener))
                            (void)WritePageSetting(st, "openWith", O::SetOpenWith(text.openWith, row.key, id));
                    ImGui::EndCombo();
                }
                ImGui::TableNextColumn();
                if (!row.isGroup && ImGui::SmallButton("Remove"))
                    (void)WritePageSetting(st, "openWith", O::SetOpenWith(text.openWith, row.key, std::nullopt));
                ImGui::PopID();
            }
            ImGui::EndTable();
        }
        ImGui::SetNextItemWidth(ImGui::GetFontSize() * 8.0f);
        ImGui::InputTextWithHint("##newext", ".ext", st.newExtension, sizeof(st.newExtension));
        ImGui::SameLine();
        const std::string newExt = Arcane::Text::NormaliseExtension(st.newExtension);   // TE3-3's, the one normaliser
        ImGui::BeginDisabled(!O::IsValidOpenWithKey(newExt));
        if (ImGui::Button("Add file type"))
        {
            (void)WritePageSetting(st, "openWith", O::SetOpenWith(text.openWith, newExt, O::OpenerId::ArcaneText()));
            st.newExtension[0] = '\0';
        }
        ImGui::EndDisabled();
        if (!O::IsValidOpenWithKey(newExt) && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
            ImGui::SetTooltip("%s", newExt.empty() ? "Type an extension (for example .cpp) to add a file type."
                                                   : "That is not a usable file type: it needs at least two characters "
                                                     "and no spaces, ';', '=', '/' or '\\'.");

        if (!st.lastNote.empty())
            ImGui::TextColored(Theme::kWarning, "%s", st.lastNote.c_str());

        ImGui::SeparatorText("Custom programs");
        if (ImGui::Button("Detect installed editors"))
        {
            st.detected = st.detect ? st.detect() : std::vector<O::DetectedEditor>{};
            st.detectRan = true;
        }
        ImGui::SetItemTooltip("Looks for Visual Studio Code, Sublime Text, Notepad++, JetBrains Rider, CLion and Neovim "
                              "in Windows Terminal (App Paths, installed programs, PATH). Nothing on the system is changed.");
        ImGui::SameLine();
        if (ImGui::Button("Add custom program"))
        {
            const O::CustomEditor blank{ O::MintCustomEditorId("program", customs.editors), "Program", "", "\"{file}\"" };
            (void)WritePageSetting(st, "customEditors", AddCustomEditor(text, blank).customEditors);
        }
        if (st.detectRan)
        {
            if (st.detected.empty())
                ImGui::TextDisabled("No supported editors were found.");
            for (std::size_t i = 0; i < st.detected.size(); ++i)
            {
                const O::DetectedEditor& d = st.detected[i];
                ImGui::PushID(static_cast<int>(i));
                const bool have = O::FindCustomEditor(customs.editors, d.editor.id) != nullptr;
                ImGui::BeginDisabled(have);
                if (ImGui::SmallButton(have ? "Added" : "Add"))
                    (void)WritePageSetting(st, "customEditors", AddCustomEditor(text, d.editor).customEditors);
                ImGui::EndDisabled();
                ImGui::SameLine();
                ImGui::Text("%s  (%s)", d.editor.name.c_str(), d.foundBy.c_str());
                ImGui::SameLine();
                ImGui::TextDisabled("%s", d.editor.exe.c_str());
                ImGui::PopID();
            }
        }

        const O::TemplateContext sample = PreviewContext(st.projectRoot ? st.projectRoot() : std::filesystem::path{},
                                                         st.solution ? st.solution() : std::filesystem::path{});
        for (std::size_t i = 0; i < customs.editors.size(); ++i)
        {
            O::CustomEditor e = customs.editors[i];
            ImGui::PushID(e.id.c_str());
            ImGui::Separator();
            bool changed = false;
            changed |= InputTextString("Name", &e.name);
            changed |= InputTextString("Program", &e.exe);
            ImGui::SameLine();
            if (ImGui::SmallButton("Browse...") && st.requestBrowseExe)
            {
                st.browseFor = e.id;
                st.requestBrowseExe();
            }
            changed |= InputTextString("Arguments", &e.args);
            ImGui::SetItemTooltip("{file} {line} {col} {project} {solution}; {{ and }} are literal braces. Empty = the quoted file.");
            const std::string preview = O::PreviewCommandLine(e, sample);
            if (preview.starts_with("error: "))
                ImGui::TextColored(Theme::kWarning, "%s", preview.c_str());
            else
                ImGui::TextDisabled("%s", preview.c_str());
            const bool remove = ImGui::SmallButton("Remove");
            ImGui::PopID();
            if (remove)
            {
                (void)RemoveProgram(st, text, e.id);
                break;   // the list changed under the loop
            }
            if (changed)
            {
                std::vector<O::CustomEditor> list = customs.editors;
                list[i] = e;
                (void)WritePageEditors(st, list);
            }
        }
        for (const std::string& p : customs.problems)
            ImGui::TextColored(Theme::kWarning, "%s", p.c_str());
        for (const std::string& r : snap.refusals)   // D-R6: what a project's config tried and was refused
            ImGui::TextColored(Theme::kWarning, "%s", r.c_str());
    }
}
