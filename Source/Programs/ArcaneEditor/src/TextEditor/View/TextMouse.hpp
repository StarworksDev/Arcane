#pragma once

// The text editor's mouse model (spec s3.4, s5.1), pure: click, drag,
// double-click word, triple-click line, Shift+click extend, Ctrl+click add or
// remove a cursor, Alt+drag column selection. The drag in progress is a
// PENDING selection beside the base set; Release() returns the full list for
// Text::TextCommands::SetSelections, which merges it and makes the last one
// primary. Geometry and word ranges come in through MouseModel (the view's
// wordAt is TE1's TextCommands::WordRangeAt), so the machine is tested
// without ImGui.

#include <Arcane/Text/Core/Rope.hpp>
#include <Arcane/Text/Core/Selection.hpp>

#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <vector>

namespace Arcane::Editor
{
    struct MouseHit
    {
        Text::ByteOffset offset = 0;
        std::uint32_t    row = 0;    // buffer row
        float            x = 0.0f;   // x in line coordinates (0 = column 0)
    };

    struct MouseModel
    {
        std::function<Text::ByteRange(Text::ByteOffset)>        wordAt;   // empty range = not on a word
        std::function<Text::ByteRange(std::uint32_t row)>       lineWithBreak;
        std::function<Text::ByteOffset(std::uint32_t row, float x)> offsetAtRowX;
    };

    enum class DragMode : std::uint8_t { None, Char, Word, Line, Column };

    class TextMouseGesture
    {
    public:
        // clickCount: ImGui's MouseClickedCount (1, 2, 3; 4 wraps to 1).
        void Press(const MouseHit& hit, int clickCount, bool ctrl, bool shift, bool alt,
                   std::span<const Text::Selection> current, const MouseModel& model);
        void Drag(const MouseHit& hit, const MouseModel& model);
        [[nodiscard]] std::vector<Text::Selection> Release();
        [[nodiscard]] bool Active() const noexcept { return m_mode != DragMode::None; }
        [[nodiscard]] DragMode Mode() const noexcept { return m_mode; }
        [[nodiscard]] bool RemoveOnly() const noexcept { return m_removedOnly; }   // a Ctrl+click that removed a cursor: no drag
        [[nodiscard]] std::vector<Text::Selection> Preview() const;   // base + pending, for drawing

    private:
        [[nodiscard]] static Text::Selection Sel(Text::ByteOffset anchor, Text::ByteOffset head)
        {
            return Text::Selection{ 0, anchor, head, std::nullopt };
        }

        DragMode                       m_mode = DragMode::None;
        std::vector<Text::Selection>   m_base;      // kept as they were at the press
        std::vector<Text::Selection>   m_pending;   // the drag's selection(s)
        Text::ByteRange                m_origin;    // the word / line the drag started on
        Text::ByteOffset               m_anchor = 0;
        std::uint32_t                  m_anchorRow = 0;
        float                          m_anchorX = 0.0f;
        bool                           m_removedOnly = false;   // Ctrl+click removed a cursor: no pending
    };
}
