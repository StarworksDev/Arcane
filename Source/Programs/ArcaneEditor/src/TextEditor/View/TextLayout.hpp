#pragma once

// Per-line horizontal layout (text editor spec s5.1). A line is a sequence of
// clusters -- a grapheme cluster, a tab, or a hex box (an invalid UTF-8 byte or
// a control character, spec s3.5) -- each with its x. A line's layout keeps
// only a checkpoint {byte, x} every kLayoutCheckpointStride clusters, so column
// <-> x is a binary search plus a walk of at most one stride, and drawing a
// long line copies only the windows the view can see.

#include <Arcane/Text/Core/Rope.hpp>
#include <Arcane/Text/Core/TextBuffer.hpp>
#include "TextEditor/TextSettings.hpp"

#include <Arcane/Core/Constant.hpp>

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace Arcane::Editor
{
    ARC_CONSTANT("layout: clusters between two x-prefix checkpoints; bounds every column <-> x walk (spec s5.1)")
    inline constexpr std::uint32_t kLayoutCheckpointStride = 64;

    // The advances a layout asks for: the view answers from the pushed ImGui
    // font, tests from a fixed-width fake.
    class GlyphAdvances
    {
    public:
        virtual ~GlyphAdvances() = default;
        [[nodiscard]] virtual float Advance(char32_t cp) const = 0;
        [[nodiscard]] virtual float HexBoxAdvance() const = 0;
        [[nodiscard]] virtual float SpaceAdvance() const = 0;
    };

    enum class ClusterKind : std::uint8_t { Text, Tab, HexBox };

    struct LayoutCluster
    {
        std::uint32_t byte = 0;      // byte column in the line
        std::uint32_t length = 0;
        float         x = 0.0f;      // from the line start
        float         width = 0.0f;
        ClusterKind   kind = ClusterKind::Text;
    };

    struct LineLayout
    {
        struct Checkpoint
        {
            std::uint32_t byte = 0;
            float         x = 0.0f;
        };
        std::vector<Checkpoint> checkpoints;   // [0] = {0, 0}
        std::uint32_t bytes = 0;
        float width = 0.0f;
    };

    // Visits the clusters of `text` -- bytes [base, base + size) of a line,
    // starting on a cluster boundary whose x is `startX`. Stops when fn returns false.
    void WalkClusters(std::string_view text, std::uint32_t base, float startX, const GlyphAdvances& glyphs,
                      std::uint32_t tabSize, const std::function<bool(const LayoutCluster&)>& fn);
    [[nodiscard]] LineLayout BuildLineLayout(std::string_view line, const GlyphAdvances& glyphs, std::uint32_t tabSize);

    // Column <-> x and the visible clusters of one buffer row, reading the rope
    // one checkpoint window at a time. The string_view handed to
    // ForEachVisible's callback is valid only during that call.
    class LineCursor
    {
    public:
        LineCursor(const Text::Rope& rope, std::uint32_t row, const LineLayout& layout, const GlyphAdvances& glyphs,
                   std::uint32_t tabSize);
        [[nodiscard]] float XForColumn(std::uint32_t byteCol);   // inside a cluster: its start
        [[nodiscard]] std::uint32_t ColumnForX(float x);          // the nearest cluster boundary
        void ForEachVisible(float x0, float x1, const std::function<void(const LayoutCluster&, std::string_view)>& fn);

    private:
        [[nodiscard]] std::string_view Window(std::size_t checkpoint);

        const Text::Rope&    m_rope;
        const LineLayout&    m_layout;
        const GlyphAdvances& m_glyphs;
        std::uint32_t        m_tab;
        Text::ByteOffset     m_lineStart;
        std::string          m_scratch;
    };

    // One layout per buffer row, kept across edits to other rows.
    class LineLayoutCache
    {
    public:
        // Replays the buffer's edits since the last Sync (drops touched rows,
        // shifts the rows below by rowDelta); clears on a glyph or tab change.
        void Sync(const Text::TextBuffer& buffer, std::uint64_t glyphGeneration, std::uint32_t tabSize);
        [[nodiscard]] const LineLayout& Get(const Text::Rope& rope, std::uint32_t row, const GlyphAdvances& glyphs);
        [[nodiscard]] std::size_t Size() const noexcept { return m_rows.size(); }
        void Clear() { m_rows.clear(); m_synced = false; }

    private:
        std::unordered_map<std::uint32_t, LineLayout> m_rows;
        std::uint64_t m_version = 0;
        std::uint64_t m_glyphs = 0;
        std::uint32_t m_tab = 1;
        bool          m_synced = false;
        std::string   m_scratch;
    };

    // ---- gutter and rows --------------------------------------------------------
    [[nodiscard]] float GutterWidth(std::uint32_t lineCount, float digitAdvance, TextLineNumbers mode);
    // The number the gutter shows for `row` (0-based) with the cursor on `cursorRow`; nullopt = none.
    [[nodiscard]] std::optional<std::uint32_t> GutterNumber(std::uint32_t row, std::uint32_t cursorRow, TextLineNumbers mode);
    struct DisplayRowRange
    {
        std::uint32_t first = 0, last = 0;   // display rows [first, last)
    };
    [[nodiscard]] DisplayRowRange VisibleDisplayRows(float scrollY, float viewHeight, float lineHeight, std::uint32_t displayRowCount);
}
