#pragma once

// The text view's paint/click seam (text editor spec s5.1; TE4-9). Row
// decorations -- current line, rulers, indent guides, whitespace, search
// matches, bracket boxes, fold arrows, bookmark and Problems markers,
// scrollbar annotations -- are overlays the view calls at fixed points of its
// Draw, in registration order, so TextEditorView stays the one place that lays
// rows out and every decoration is drawn from the same row geometry.

#include <Arcane/Text/Core/TextLayoutExtras.hpp>

#include <imgui.h>
#include <imgui_internal.h>   // ImRect

#include <cstdint>
#include <functional>
#include <string_view>

namespace Arcane::Editor
{
    class TextEditorView;

    struct TextRowPaint
    {
        ImDrawList* drawList = nullptr;
        const TextEditorView* view = nullptr;
        std::uint32_t bufferRow = 0, displayRow = 0;
        ImVec2 rowMin{}, rowMax{};      // the row's band across the text area, screen space
        float textX = 0.0f;             // screen x of byte column 0 (after horizontal scroll)
        std::string_view text;          // the row's bytes, no line break; valid during the call
        float spaceWidth = 0.0f;        // the advance of ' ' in the text font (rulers, guides)
        std::function<float(std::uint32_t byteCol)> xAt;   // screen x of a byte column on this row (the row's LineCursor)
    };

    struct TextGutterPaint
    {
        ImDrawList* drawList = nullptr;
        const TextEditorView* view = nullptr;
        std::uint32_t bufferRow = 0, displayRow = 0;
        ImVec2 rowMin{}, rowMax{};      // the row's band across the gutter
        Text::GutterColumns columns{};
        bool gutterHovered = false;     // the mouse is anywhere over the gutter this frame
    };

    struct TextGutterClick
    {
        std::uint32_t bufferRow = 0;
        float xInGutter = 0.0f;
        ImGuiMouseButton button = ImGuiMouseButton_Left;
        Text::GutterColumns columns{};
    };

    struct TextScrollbarPaint
    {
        ImDrawList* drawList = nullptr;
        const TextEditorView* view = nullptr;
        ImRect track{};
        std::uint32_t displayRowCount = 0;
    };

    class ITextViewOverlay
    {
    public:
        virtual ~ITextViewOverlay() = default;
        virtual void BeginFrame(const TextEditorView&) {}
        virtual void RowBackground(const TextRowPaint&) {}       // under selections and text
        virtual void RowForeground(const TextRowPaint&) {}       // over text and carets
        virtual void Gutter(const TextGutterPaint&) {}
        virtual bool GutterClicked(const TextGutterClick&) { return false; }   // true = consumed (the view does nothing else)
        virtual void Scrollbar(const TextScrollbarPaint&) {}
    };
}
