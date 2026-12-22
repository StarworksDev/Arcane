#include "TextEditor/View/GutterOverlays.hpp"

#include <Arcane/Text/Core/FoldActions.hpp>
#include "Widgets/EditorTheme.hpp"
#include "Widgets/IconsLucide.h"

#include <imgui.h>

namespace Arcane::Editor
{
    void FoldGutterOverlay::Gutter(const TextGutterPaint& p)
    {
        const Text::Rope& rope = m_model.buffer.Text();
        const bool folded = m_model.folds.IsFoldedAt(rope, p.bufferRow);
        if (!folded && (!p.gutterHovered || !m_model.folds.FoldableAt(rope, p.bufferRow, TabSize()))) return;   // open arrows: on hover
        const char* icon = folded ? ICON_LC_CHEVRON_RIGHT : ICON_LC_CHEVRON_DOWN;
        const ImVec2 size = ImGui::CalcTextSize(icon);
        const ImVec2 at(p.rowMin.x + p.columns.foldX + (p.columns.foldW - size.x) * 0.5f,
                        p.rowMin.y + ((p.rowMax.y - p.rowMin.y) - size.y) * 0.5f);
        p.drawList->AddText(at, ImGui::GetColorU32(folded ? Theme::kText : Theme::kTextDim), icon);
    }

    bool FoldGutterOverlay::GutterClicked(const TextGutterClick& c)
    {
        if (c.button != ImGuiMouseButton_Left) return false;
        if (c.xInGutter < c.columns.foldX || c.xInGutter >= c.columns.foldX + c.columns.foldW) return false;
        if (!Text::FoldCommands::ToggleFoldAt(m_model.folds, m_model.display, m_model.buffer.Text(), c.bufferRow, TabSize()))
            return false;
        // A caret inside the new fold moves to its header (no caret rests in hidden rows).
        Text::TextCommands cmd(m_model.buffer, m_model.selections, DefaultEditContext(m_model));
        Text::FoldCommands::MoveCaretsOutOfFolds(m_model.folds, m_model.display, cmd);
        return true;
    }

    void FoldGutterOverlay::RowForeground(const TextRowPaint& p)
    {
        if (!m_model.folds.IsFoldedAt(m_model.buffer.Text(), p.bufferRow)) return;
        const float x0 = p.xAt(static_cast<std::uint32_t>(p.text.size())) + p.spaceWidth;
        const ImVec2 size = ImGui::CalcTextSize("...");
        const float padX = p.spaceWidth * 0.5f;
        const ImVec2 a(x0, p.rowMin.y + 1.0f), b(x0 + size.x + padX * 2.0f, p.rowMax.y - 1.0f);
        p.drawList->AddRectFilled(a, b, ImGui::GetColorU32(Theme::kPanelRaised), (b.y - a.y) * 0.3f);
        p.drawList->AddText(ImVec2(x0 + padX, p.rowMin.y + ((p.rowMax.y - p.rowMin.y) - size.y) * 0.5f),
                            ImGui::GetColorU32(Theme::kTextDim), "...");
    }
}
