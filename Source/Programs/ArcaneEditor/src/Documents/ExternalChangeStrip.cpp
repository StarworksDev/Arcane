#include "Documents/ExternalChangeStrip.hpp"

#include <imgui.h>

namespace Arcane::Editor
{
    bool ExternalChangeStrip::Draw()
    {
        if (!m_conflict && !m_history)
            return false;
        ImGui::PushID("##external_change_strip");
        if (m_conflict)
        {
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted((m_file + " changed on disk, and you have unsaved changes here.").c_str());
            ImGui::SameLine();
            if (ImGui::SmallButton("Reload (discard mine)"))
                ChooseReload();
            ImGui::SameLine();
            if (ImGui::SmallButton("Keep mine"))
                ChooseKeepMine();
        }
        else
        {
            ImGui::AlignTextToFramePadding();
            ImGui::TextDisabled("%s", std::string(kHistoryClearedText).c_str());
            ImGui::SameLine();
            if (ImGui::SmallButton("Dismiss"))
                Dismiss();
        }
        ImGui::PopID();
        ImGui::Separator();
        return true;
    }
}
