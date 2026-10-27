#pragma once

// Selections (spec s3.4). anchor/head are byte offsets; reversed = anchor > head.
// goalColumn keeps the display column across up/down through short lines. A
// SelectionSet stays sorted and disjoint. Merge rule: overlapping, same start,
// or a cursor touching another selection's boundary (two non-empty selections
// that only touch stay separate). The NEWEST selection (highest id) is primary,
// and the view follows it. A drag in progress is a separate pending selection
// merged on release.

#include <Arcane/Modules/ArcaneTextApi.hpp>
#include <Arcane/Text/Core/Anchor.hpp>
#include <Arcane/Text/Core/TextTypes.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <utility>
#include <vector>

namespace Arcane::Text
{
    struct Selection
    {
        std::uint32_t id = 0;
        ByteOffset anchor = 0;
        ByteOffset head = 0;
        std::optional<std::uint32_t> goalColumn;

        [[nodiscard]] ByteOffset Start() const noexcept { return std::min(anchor, head); }
        [[nodiscard]] ByteOffset End() const noexcept { return std::max(anchor, head); }
        [[nodiscard]] bool Empty() const noexcept { return anchor == head; }
        [[nodiscard]] bool Reversed() const noexcept { return anchor > head; }
        [[nodiscard]] ByteRange Range() const noexcept { return { Start(), End() }; }

        friend bool operator==(const Selection&, const Selection&) = default;
    };

    class ARC_TEXT_API SelectionSet
    {
    public:
        SelectionSet();                                        // one cursor at 0
        explicit SelectionSet(std::vector<Selection> sels);    // normalized; empty input -> one cursor at 0
        [[nodiscard]] static SelectionSet Cursor(ByteOffset at);

        [[nodiscard]] std::span<const Selection> All() const noexcept { return m_sels; }
        [[nodiscard]] std::size_t Size() const noexcept { return m_sels.size(); }
        [[nodiscard]] const Selection& Primary() const noexcept { return m_sels[PrimaryIndex()]; }
        [[nodiscard]] std::size_t PrimaryIndex() const noexcept;
        [[nodiscard]] std::uint32_t AllocateId() noexcept { return m_nextId++; }

        std::uint32_t Add(ByteOffset anchor, ByteOffset head, std::optional<std::uint32_t> goal = std::nullopt);
        void SetSingle(ByteOffset anchor, ByteOffset head);
        void Replace(std::vector<Selection> sels);   // keeps ids; normalizes

        template <class F>
        void ForEach(F&& f) const
        {
            for (const Selection& s : m_sels) f(s);
        }

        // f(Selection&) per selection, then normalize.
        template <class F>
        void MoveWith(F&& f)
        {
            for (Selection& s : m_sels) f(s);
            Normalize(m_sels);
        }

        // f(head, goal) -> std::pair<ByteOffset, std::optional<std::uint32_t>>; anchors stay.
        template <class F>
        void MoveHeadsWith(F&& f)
        {
            for (Selection& s : m_sels)
            {
                auto [head, goal] = f(s.head, s.goalColumn);
                s.head = head;
                s.goalColumn = goal;
            }
            Normalize(m_sels);
        }

        // Same signature; every selection collapses to a cursor at the new head.
        template <class F>
        void MoveCursorsWith(F&& f)
        {
            for (Selection& s : m_sels)
            {
                auto [head, goal] = f(s.head, s.goalColumn);
                s.anchor = s.head = head;
                s.goalColumn = goal;
            }
            Normalize(m_sels);
        }

        // Edits made through ANOTHER view or an external append: cursors map
        // Right, a non-empty selection's start Right and end Left.
        void ApplyEdits(std::span<const EditShift> edits);
        void ClampTo(ByteOffset size);

        void SetPending(ByteOffset anchor, ByteOffset head);
        void ClearPending() noexcept { m_pending.reset(); }
        [[nodiscard]] const std::optional<Selection>& Pending() const noexcept { return m_pending; }
        void CommitPending();
        [[nodiscard]] std::vector<Selection> AllWithPending() const;

        friend bool operator==(const SelectionSet& a, const SelectionSet& b)
        {
            return a.m_sels == b.m_sels && a.m_pending == b.m_pending;
        }

    private:
        static void Normalize(std::vector<Selection>& sels);

        std::vector<Selection> m_sels;
        std::optional<Selection> m_pending;
        std::uint32_t m_nextId = 1;
    };
}
