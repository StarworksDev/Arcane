#include <Arcane/Text/Core/Selection.hpp>

namespace Arcane::Text
{
    namespace
    {
        // a.Start() <= b.Start().
        bool ShouldMerge(const Selection& a, const Selection& b) noexcept
        {
            if (b.Start() < a.End()) return true;                                 // overlap
            if (b.Start() == a.Start()) return true;                              // same start
            if (b.Start() == a.End() && (a.Empty() || b.Empty())) return true;    // a cursor touching a boundary
            return false;
        }

        Selection MergeTwo(const Selection& a, const Selection& b) noexcept
        {
            const Selection& newer = a.id > b.id ? a : b;
            const Selection& older = a.id > b.id ? b : a;
            const ByteOffset start = std::min(a.Start(), b.Start());
            const ByteOffset end = std::max(a.End(), b.End());
            const bool reversed = !newer.Empty() ? newer.Reversed() : older.Reversed();
            Selection m;
            m.id = newer.id;
            m.anchor = reversed ? end : start;
            m.head = reversed ? start : end;
            m.goalColumn = newer.goalColumn;
            return m;
        }
    }

    SelectionSet::SelectionSet() { m_sels.push_back({ 0, 0, 0, std::nullopt }); }

    SelectionSet::SelectionSet(std::vector<Selection> sels)
    {
        if (sels.empty()) sels.push_back({ 0, 0, 0, std::nullopt });
        Replace(std::move(sels));
    }

    SelectionSet SelectionSet::Cursor(ByteOffset at)
    {
        SelectionSet s;
        s.m_sels[0].anchor = s.m_sels[0].head = at;
        return s;
    }

    std::size_t SelectionSet::PrimaryIndex() const noexcept
    {
        std::size_t best = 0;
        for (std::size_t i = 1; i < m_sels.size(); ++i)
            if (m_sels[i].id > m_sels[best].id) best = i;
        return best;
    }

    std::uint32_t SelectionSet::Add(ByteOffset anchor, ByteOffset head, std::optional<std::uint32_t> goal)
    {
        const std::uint32_t id = AllocateId();
        m_sels.push_back({ id, anchor, head, goal });
        Normalize(m_sels);
        return id;
    }

    void SelectionSet::SetSingle(ByteOffset anchor, ByteOffset head)
    {
        m_sels.clear();
        m_sels.push_back({ AllocateId(), anchor, head, std::nullopt });
    }

    void SelectionSet::Replace(std::vector<Selection> sels)
    {
        if (sels.empty()) sels.push_back({ AllocateId(), 0, 0, std::nullopt });
        for (const Selection& s : sels) m_nextId = std::max(m_nextId, s.id + 1);
        Normalize(sels);
        m_sels = std::move(sels);
    }

    void SelectionSet::ApplyEdits(std::span<const EditShift> edits)
    {
        if (edits.empty()) return;
        const EditShiftMap map(edits);
        const auto shift = [&map](Selection& s) {
            if (s.Empty())
            {
                s.anchor = s.head = map.Map(s.head, Bias::Right);
                return;
            }
            const ByteOffset start = map.Map(s.Start(), Bias::Right);
            ByteOffset end = map.Map(s.End(), Bias::Left);
            if (start > end) end = start;   // a deletion swallowed it: collapse
            const bool reversed = s.Reversed();
            s.anchor = reversed ? end : start;
            s.head = reversed ? start : end;
        };
        for (Selection& s : m_sels) shift(s);
        if (m_pending) shift(*m_pending);
        Normalize(m_sels);
    }

    void SelectionSet::ClampTo(ByteOffset size)
    {
        for (Selection& s : m_sels)
        {
            s.anchor = std::min(s.anchor, size);
            s.head = std::min(s.head, size);
        }
        if (m_pending)
        {
            m_pending->anchor = std::min(m_pending->anchor, size);
            m_pending->head = std::min(m_pending->head, size);
        }
        Normalize(m_sels);
    }

    void SelectionSet::SetPending(ByteOffset anchor, ByteOffset head)
    {
        if (!m_pending) m_pending = Selection{ AllocateId(), anchor, head, std::nullopt };
        m_pending->anchor = anchor;
        m_pending->head = head;
    }

    void SelectionSet::CommitPending()
    {
        if (!m_pending) return;
        m_sels.push_back(*m_pending);
        m_pending.reset();
        Normalize(m_sels);
    }

    std::vector<Selection> SelectionSet::AllWithPending() const
    {
        std::vector<Selection> all = m_sels;
        if (m_pending) all.push_back(*m_pending);
        Normalize(all);
        return all;
    }

    void SelectionSet::Normalize(std::vector<Selection>& sels)
    {
        std::sort(sels.begin(), sels.end(), [](const Selection& a, const Selection& b) {
            return a.Start() != b.Start() ? a.Start() < b.Start() : a.End() < b.End();
        });
        std::vector<Selection> out;
        out.reserve(sels.size());
        for (const Selection& s : sels)
        {
            if (!out.empty() && ShouldMerge(out.back(), s))
            {
                out.back() = MergeTwo(out.back(), s);
                continue;
            }
            out.push_back(s);
        }
        sels = std::move(out);
    }
}
