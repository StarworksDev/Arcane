#pragma once

// Gutter overlays (text editor spec s5.1): fold arrows (TE4-12) and, from
// TE4-15, bookmark and Problems markers. Each draws in its own GutterColumns
// slot and consumes clicks only there.

#include "TextEditor/View/TextModel.hpp"
#include "TextEditor/View/TextViewOverlay.hpp"

#include <cstdint>
#include <functional>
#include <utility>

namespace Arcane::Editor
{
    class FoldGutterOverlay final : public ITextViewOverlay
    {
    public:
        // `model` is the view's own (folds are per view); `tabSize` the document's indent width.
        FoldGutterOverlay(TextModel& model, std::function<std::uint32_t()> tabSize) : m_model(model), m_tabSize(std::move(tabSize)) {}
        void Gutter(const TextGutterPaint& p) override;
        bool GutterClicked(const TextGutterClick& c) override;
        void RowForeground(const TextRowPaint& p) override;   // the "..." after a folded header's text

    private:
        [[nodiscard]] std::uint32_t TabSize() const { return m_tabSize ? m_tabSize() : 4u; }
        TextModel& m_model;
        std::function<std::uint32_t()> m_tabSize;
    };
}
