#include "TextEditor/View/FindBar.hpp"

#include "Input/EditorActions.hpp"
#include "Widgets/EditorTheme.hpp"
#include "Widgets/EditorWidgets.hpp"
#include "Widgets/IconsLucide.h"

#include <imgui.h>

#include <algorithm>
#include <string>

namespace Arcane::Editor
{
    namespace
    {
        void Tooltip(const char* text)
        {
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip)) ImGui::SetTooltip("%s", text);
        }
    }

    std::optional<bool> DrawCursorConfirmModal(bool pending, std::uint64_t count, std::uint32_t maxCursors)
    {
        const char* id = "Create cursors?";
        if (pending && !ImGui::IsPopupOpen(id)) ImGui::OpenPopup(id);
        std::optional<bool> answer;
        if (ImGui::BeginPopupModal(id, nullptr, ImGuiWindowFlags_AlwaysAutoResize))
        {
            if (!pending)
            {
                ImGui::CloseCurrentPopup();
            }
            else
            {
                ImGui::Text("Create %llu cursors?", static_cast<unsigned long long>(count));   // matches (Alt+Enter) or a text.* command (TE4-24)
                ImGui::TextDisabled("That is more than editor.text.maxCursors (%u).", maxCursors);
                if (ImGui::Button("Create cursors")) { answer = true; ImGui::CloseCurrentPopup(); }
                ImGui::SameLine();
                if (ImGui::Button("Cancel") || EditorActions::Get().Pressed("ui.cancel")) { answer = false; ImGui::CloseCurrentPopup(); }
            }
            ImGui::EndPopup();
        }
        return answer;
    }

    FindBarDrawResult DrawFindBar(FindBarModel& model, const FindBarFrame& frame, FindBarUiState& ui)
    {
        FindBarDrawResult out;
        if (!model.IsOpen()) return out;
        // Escape closes the bar while one of its fields is being typed in. Read before the fields:
        // a field cancels itself on Escape, so it is no longer active once drawn.
        const bool cancel = (ui.queryWasActive || ui.replaceWasActive) && EditorActions::Get().Pressed("ui.cancel");
        ImGui::PushID("findbar");
        const float side = ImGui::GetFrameHeight();
        ImGui::BeginDisabled(model.ReadOnly());   // a read-only document cannot be replaced into
        if (ImGui::Button(model.ReplaceMode() ? ICON_LC_CHEVRON_DOWN "##mode" : ICON_LC_CHEVRON_RIGHT "##mode", ImVec2(side, side)))
            model.SetReplaceMode(!model.ReplaceMode());
        ImGui::EndDisabled();
        Tooltip(model.ReadOnly() ? "Replace is unavailable: this document is read-only" : "Toggle replace");
        ImGui::SameLine();
        const float fieldWidth = std::max(side * 8.0f, ImGui::GetContentRegionAvail().x * 0.4f);

        if (ui.focusQuery) { ImGui::SetKeyboardFocusHere(); ui.focusQuery = false; }
        std::string query = model.QueryText();
        ImGui::SetNextItemWidth(fieldWidth);
        const bool enter = InputTextString("##query", &query, ImGuiInputTextFlags_EnterReturnsTrue);
        const bool queryActive = ImGui::IsItemActive();
        if (query != model.QueryText()) model.SetQueryText(std::move(query));
        if (enter)
        {
            if (ImGui::GetIO().KeyShift) model.Previous();
            else model.Next();
            ui.focusQuery = true;                                    // keep typing in the field
        }
        // Alt+Enter: the single-line field does not validate on it (imgui_widgets.cpp:5151-5153), so it is read here.
        if (queryActive && ImGui::IsKeyChordPressed(ImGuiMod_Alt | ImGuiKey_Enter)) model.SelectAllAsCursors();

        ImGui::SameLine();
        if (IconToggle(ICON_LC_CASE_SENSITIVE "##case", model.CaseSensitive())) model.SetCaseSensitive(!model.CaseSensitive());
        Tooltip("Match case");
        ImGui::SameLine();
        if (IconToggle(ICON_LC_WHOLE_WORD "##word", model.WholeWord())) model.SetWholeWord(!model.WholeWord());
        Tooltip("Match whole word");
        ImGui::SameLine();
        if (IconToggle(ICON_LC_REGEX "##regex", model.Regex())) model.SetRegex(!model.Regex());
        Tooltip("Use regular expression");
        ImGui::SameLine();
        if (IconToggle(ICON_LC_TEXT_SELECT "##insel", model.InSelection()) && frame.selections)
            model.SetInSelection(!model.InSelection(), *frame.selections);
        Tooltip("Find in selection");
        ImGui::SameLine();
        if (!model.ErrorText().empty())
        {
            ImGui::PushStyleColor(ImGuiCol_Text, Theme::kError);
            ImGui::TextUnformatted(model.ErrorText().c_str());
            ImGui::PopStyleColor();
        }
        else
        {
            const std::string count = model.CountText();
            ImGui::TextUnformatted(count.c_str());
        }
        ImGui::SameLine();
        if (ImGui::Button(ICON_LC_ARROW_UP "##prev")) model.Previous();
        Tooltip("Previous match (Shift+Enter)");
        ImGui::SameLine();
        if (ImGui::Button(ICON_LC_ARROW_DOWN "##next")) model.Next();
        Tooltip("Next match (Enter)");
        ImGui::SameLine();
        if (ImGui::Button(ICON_LC_X "##close")) out.closeRequested = true;
        Tooltip("Close (Escape)");

        bool replaceActive = false;
        if (model.ReplaceMode())
        {
            ImGui::Dummy(ImVec2(side, side));
            ImGui::SameLine();
            if (ui.focusReplace) { ImGui::SetKeyboardFocusHere(); ui.focusReplace = false; }
            std::string replacement = model.ReplaceText();
            ImGui::SetNextItemWidth(fieldWidth);
            const bool replaceEnter = InputTextString("##replace", &replacement, ImGuiInputTextFlags_EnterReturnsTrue);
            replaceActive = ImGui::IsItemActive();
            if (replacement != model.ReplaceText()) model.SetReplaceText(std::move(replacement));
            if (replaceEnter) { model.Replace(); ui.focusReplace = true; }
            ImGui::SameLine();
            if (ImGui::Button(ICON_LC_REPLACE " Replace")) model.Replace();
            Tooltip("Replace this match and find the next");
            ImGui::SameLine();
            if (ImGui::Button(ICON_LC_REPLACE_ALL " Replace All")) model.ReplaceAll();
            Tooltip("Replace every match (one undo step)");
        }

        ui.queryWasActive = queryActive;
        ui.replaceWasActive = replaceActive;
        if (cancel) out.closeRequested = true;
        if (const std::optional<bool> yes = DrawCursorConfirmModal(model.PendingCursorConfirmation(), model.PendingCursorCount(), frame.maxCursors))
            model.ConfirmCursors(*yes);
        ImGui::PopID();
        return out;
    }
}
