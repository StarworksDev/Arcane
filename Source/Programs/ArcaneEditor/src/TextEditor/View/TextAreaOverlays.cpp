#include "TextEditor/View/TextAreaOverlays.hpp"

#include "TextEditor/TextSettings.hpp"
#include "TextEditor/View/TextEditorView.hpp"
#include "Widgets/EditorTheme.hpp"

#include <Arcane/Config/Settings.hpp>

#include <algorithm>
#include <cmath>

namespace Arcane::Editor
{
    TextAreaOverlay::TextAreaOverlay(std::function<std::uint32_t()> indentWidth) : m_indentWidth(std::move(indentWidth)) {}

    void TextAreaOverlay::BeginFrame(const TextEditorView& view)
    {
        const TextSettings& s = Arcane::Settings<TextSettings>();
        m_currentLine = s.highlightCurrentLine;
        m_guides = s.indentGuides;
        m_whitespace = static_cast<Text::WhitespaceMode>(s.renderWhitespace);
        m_tabSize = std::max<std::uint32_t>(1, m_indentWidth ? m_indentWidth() : static_cast<std::uint32_t>(s.tabSize));
        if (s.rulers != m_rulerText) { m_rulerText = s.rulers; m_rulers = Text::ParseRulers(m_rulerText); }

        const Text::Rope& rope = view.Buffer().Text();
        m_caretRows.clear();
        m_selected.clear();
        for (const Text::Selection& sel : view.Selections().All())
        {
            m_caretRows.push_back(rope.OffsetToPoint(sel.head).row);
            if (sel.anchor != sel.head) m_selected.push_back({ std::min(sel.anchor, sel.head), std::max(sel.anchor, sel.head) });
        }
        std::sort(m_caretRows.begin(), m_caretRows.end());

        m_guideColumns.clear();
        if (!m_guides) return;
        const std::uint32_t firstD = view.FirstVisibleDisplayRow(), lastD = view.LastVisibleDisplayRow();
        if (lastD < firstD) return;
        std::string line;
        const auto indentOf = [&](std::uint32_t row)
        {
            line.clear();
            rope.CopyTo({ rope.LineStart(row), rope.LineEnd(row) }, line);
            return Text::MeasureIndent(line, m_tabSize);
        };
        std::vector<std::uint32_t> rows;
        std::vector<std::optional<std::uint32_t>> indents;
        for (std::uint32_t d = firstD; d <= lastD; ++d)
        {
            const std::uint32_t row = view.Display().DisplayRowToBuffer(d);
            rows.push_back(row);
            indents.push_back(indentOf(row));
        }
        // The nearest non-blank rows outside the view, looked for at most one view-height away.
        const std::uint32_t span = lastD - firstD + 1;
        std::optional<std::uint32_t> above, below;
        for (std::uint32_t k = 1; k <= span && rows.front() >= k && !above; ++k) above = indentOf(rows.front() - k);
        for (std::uint32_t k = 1; k <= span && rows.back() + k < rope.LineCount() && !below; ++k) below = indentOf(rows.back() + k);
        const auto columns = Text::IndentGuideColumns(indents, above, below, m_tabSize);
        for (std::size_t i = 0; i < rows.size(); ++i) m_guideColumns[rows[i]] = columns[i];
    }

    void TextAreaOverlay::RowBackground(const TextRowPaint& p)
    {
        if (m_currentLine && std::binary_search(m_caretRows.begin(), m_caretRows.end(), p.bufferRow))
            p.drawList->AddRectFilled(p.rowMin, p.rowMax, ImGui::GetColorU32(Theme::kPanelRaised));
        const float space = p.spaceWidth;
        for (const std::uint32_t col : m_rulers)
        {
            const float x = std::floor(p.textX + static_cast<float>(col) * space) + 0.5f;
            p.drawList->AddLine(ImVec2(x, p.rowMin.y), ImVec2(x, p.rowMax.y), ImGui::GetColorU32(Theme::kBorder));
        }
    }

    void TextAreaOverlay::RowForeground(const TextRowPaint& p)
    {
        const float space = p.spaceWidth;
        if (const auto it = m_guideColumns.find(p.bufferRow); it != m_guideColumns.end())
        {
            const ImU32 guide = ImGui::GetColorU32(Theme::WithAlpha(Theme::kTextDim, 0.25f));
            for (const std::uint32_t col : it->second)
            {
                const float x = std::floor(p.textX + static_cast<float>(col) * space) + 0.5f;
                p.drawList->AddLine(ImVec2(x, p.rowMin.y), ImVec2(x, p.rowMax.y), guide);
            }
        }
        if (m_whitespace == Text::WhitespaceMode::None) return;
        std::vector<Text::ByteRange> selectedCols;
        if (m_whitespace == Text::WhitespaceMode::Selection)
        {
            const Text::ByteOffset ls = p.view->Buffer().Text().LineStart(p.bufferRow);
            const Text::ByteOffset le = ls + p.text.size();
            for (const Text::ByteRange& s : m_selected)
                if (s.end > ls && s.begin <= le) selectedCols.push_back({ std::max(s.begin, ls) - ls, std::min(s.end, le) - ls });
            if (selectedCols.empty()) return;
        }
        const ImU32 dim = ImGui::GetColorU32(Theme::WithAlpha(Theme::kTextDim, 0.6f));
        const float cy = (p.rowMin.y + p.rowMax.y) * 0.5f;
        const float dot = std::max(1.0f, (p.rowMax.y - p.rowMin.y) * 0.06f);
        for (const Text::WhitespaceMark& m : Text::WhitespaceMarks(p.text, m_whitespace, selectedCols))
        {
            const float x0 = p.xAt(m.byteCol);
            const float x1 = p.xAt(m.byteCol + 1);
            if (m.kind == Text::WhitespaceKind::Space)
            {
                p.drawList->AddCircleFilled(ImVec2((x0 + x1) * 0.5f, cy), dot, dim);
                continue;
            }
            const float pad = dot * 2.0f;                               // a tab: a line with an arrow head
            p.drawList->AddLine(ImVec2(x0 + pad, cy), ImVec2(x1 - pad, cy), dim);
            p.drawList->AddLine(ImVec2(x1 - pad - pad, cy - pad), ImVec2(x1 - pad, cy), dim);
            p.drawList->AddLine(ImVec2(x1 - pad - pad, cy + pad), ImVec2(x1 - pad, cy), dim);
        }
    }

    void SearchHighlightOverlay::RowBackground(const TextRowPaint& p)
    {
        if (m_now.matches.empty() && !m_now.active) return;
        const Text::ByteOffset ls = p.view->Buffer().Text().LineStart(p.bufferRow);
        const Text::ByteOffset le = ls + p.text.size();
        const float thin = std::max(1.0f, ImGui::GetFontSize() * 0.12f);
        const auto paint = [&](Text::ByteRange r, ImU32 color)
        {
            if (r.end < ls || r.begin > le) return;
            const auto c0 = static_cast<std::uint32_t>(std::max(r.begin, ls) - ls);
            const auto c1 = static_cast<std::uint32_t>(std::min(r.end, le) - ls);
            const float x0 = p.xAt(c0);
            float x1 = p.xAt(c1);
            if (r.end > le) x1 += p.spaceWidth;                           // the match continues past the line break
            if (x1 - x0 < thin) x1 = x0 + thin;                           // an empty match is a thin bar
            p.drawList->AddRectFilled(ImVec2(x0, p.rowMin.y), ImVec2(x1, p.rowMax.y), color);
        };
        const ImU32 other = ImGui::GetColorU32(Theme::WithAlpha(Theme::kAmber, 0.30f));
        const auto first = std::lower_bound(m_now.matches.begin(), m_now.matches.end(), ls,
                                            [](const Text::ByteRange& m, Text::ByteOffset v) { return m.end < v; });
        for (auto it = first; it != m_now.matches.end() && it->begin <= le; ++it) paint(*it, other);
        if (m_now.active) paint(*m_now.active, ImGui::GetColorU32(Theme::WithAlpha(Theme::kAccent, 0.55f)));
    }
}
