#pragma once

// Text-area overlays (text editor spec s5.1; TE4-9): the current-line band,
// column rulers, indent guides and whitespace marks (TextAreaOverlay), and
// search-match backgrounds with a distinct active match (SearchHighlightOverlay,
// fed by the find bar and, in TE5, by vim's hlsearch).

#include <Arcane/Text/Core/Rope.hpp>
#include <Arcane/Text/Core/Selection.hpp>
#include <Arcane/Text/Core/TextLayoutExtras.hpp>
#include "TextEditor/View/TextViewOverlay.hpp"

#include <functional>
#include <optional>
#include <span>
#include <string>
#include <unordered_map>
#include <vector>

namespace Arcane::Editor
{
    class TextAreaOverlay final : public ITextViewOverlay
    {
    public:
        // The document's indent width (TE4-18: detected or set), the guides' step.
        explicit TextAreaOverlay(std::function<std::uint32_t()> indentWidth);
        void BeginFrame(const TextEditorView& view) override;
        void RowBackground(const TextRowPaint& p) override;
        void RowForeground(const TextRowPaint& p) override;

    private:
        std::function<std::uint32_t()> m_indentWidth;
        bool m_currentLine = true;
        bool m_guides = true;
        Text::WhitespaceMode m_whitespace = Text::WhitespaceMode::Selection;
        std::uint32_t m_tabSize = 4;
        std::string m_rulerText;
        std::vector<std::uint32_t> m_rulers;
        std::vector<std::uint32_t> m_caretRows;                 // sorted
        std::vector<Text::ByteRange> m_selected;                // non-empty selections
        std::unordered_map<std::uint32_t, std::vector<std::uint32_t>> m_guideColumns;   // this frame's visible rows
    };

    struct MatchHighlights
    {
        std::span<const Text::ByteRange> matches;   // sorted, disjoint; valid for this frame
        std::optional<Text::ByteRange> active;
    };

    class SearchHighlightOverlay final : public ITextViewOverlay
    {
    public:
        explicit SearchHighlightOverlay(std::function<MatchHighlights()> source) : m_source(std::move(source)) {}
        void BeginFrame(const TextEditorView&) override { m_now = m_source ? m_source() : MatchHighlights{}; }
        void RowBackground(const TextRowPaint& p) override;

    private:
        std::function<MatchHighlights()> m_source;
        MatchHighlights m_now;
    };
}
