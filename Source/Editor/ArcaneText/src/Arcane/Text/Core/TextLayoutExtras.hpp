#pragma once

// Pure layout for the text area's extras (text editor spec s5.1; TE4-9, TE4-16):
// whitespace marks, indent guides, rulers, the gutter's columns, scrollbar
// ticks. No ImGui: the overlays (View/TextAreaOverlays, GutterOverlays,
// ScrollbarOverlay) turn these into draw calls.

#include <Arcane/Modules/ArcaneTextApi.hpp>
#include <Arcane/Text/Core/Rope.hpp>

#include <cstdint>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

namespace Arcane::Text
{
    // = Editor::RenderWhitespace by ordinal (editor.text.renderWhitespace).
    enum class WhitespaceMode : std::uint8_t { None = 0, Boundary = 1, Selection = 2, All = 3 };
    enum class WhitespaceKind : std::uint8_t { Space, Tab };
    struct WhitespaceMark { std::uint32_t byteCol = 0; WhitespaceKind kind = WhitespaceKind::Space; };

    // Boundary: every tab, and every space except a single one between two non-whitespace
    // characters. Selection: whitespace inside `selectedCols` (line-relative byte ranges).
    [[nodiscard]] ARC_TEXT_API std::vector<WhitespaceMark> WhitespaceMarks(std::string_view line, WhitespaceMode mode,
                                                              std::span<const ByteRange> selectedCols);

    // The leading whitespace's width in columns (tabs to the next stop); nullopt = a blank line.
    [[nodiscard]] ARC_TEXT_API std::optional<std::uint32_t> MeasureIndent(std::string_view line, std::uint32_t tabSize);

    // Guide columns per row of a visible block: one at every multiple of indentSize below the
    // row's indent. A blank row takes min(previous non-blank, next non-blank); `above`/`below`
    // are the nearest non-blank rows outside the block (nullopt = none, counts as 0).
    [[nodiscard]] ARC_TEXT_API std::vector<std::vector<std::uint32_t>> IndentGuideColumns(std::span<const std::optional<std::uint32_t>> indents,
                                                                             std::optional<std::uint32_t> above,
                                                                             std::optional<std::uint32_t> below,
                                                                             std::uint32_t indentSize);

    // editor.text.rulers: "80, 120" -> {80, 120}; junk, zero and duplicates are dropped; sorted.
    [[nodiscard]] ARC_TEXT_API std::vector<std::uint32_t> ParseRulers(std::string_view text);

    // The gutter, left to right: bookmark/Problems markers, line numbers, fold arrows.
    struct GutterColumns
    {
        float markerX = 0.0f, markerW = 0.0f;
        float numbersX = 0.0f, numbersW = 0.0f;
        float foldX = 0.0f, foldW = 0.0f;
        float total = 0.0f;
    };
    // Markers and folds are one line-height square each, around the numbers column TE2 sizes
    // (GutterWidth: 0 when line numbers are off).
    [[nodiscard]] ARC_TEXT_API GutterColumns ComputeGutterColumns(float numbersWidth, float lineHeight);
}
