#include <Arcane/Text/Core/Anchor.hpp>

#include <algorithm>
#include <cassert>

namespace Arcane::Text
{
    EditShiftMap::EditShiftMap(std::span<const EditShift> edits) : m_edits(edits)
    {
        m_deltaBefore.resize(edits.size() + 1);
        std::int64_t d = 0;
        for (std::size_t i = 0; i < edits.size(); ++i)
        {
            m_deltaBefore[i] = d;
            d += static_cast<std::int64_t>(edits[i].newLength) - static_cast<std::int64_t>(edits[i].end - edits[i].begin);
        }
        m_deltaBefore[edits.size()] = d;
    }

    ByteOffset EditShiftMap::Map(ByteOffset o, Bias bias) const noexcept
    {
        // k = the edits that begin at or before o; edit k-1 is the only one that can contain o.
        const auto it = std::upper_bound(m_edits.begin(), m_edits.end(), o,
                                         [](ByteOffset v, const EditShift& e) { return v < e.begin; });
        const auto k = static_cast<std::size_t>(it - m_edits.begin());
        if (k == 0) return o;
        const std::size_t m = k - 1;
        const EditShift& e = m_edits[m];
        if (o == e.begin || o < e.end)
        {
            const auto begin = static_cast<ByteOffset>(static_cast<std::int64_t>(e.begin) + m_deltaBefore[m]);
            return bias == Bias::Left ? begin : begin + e.newLength;
        }
        return static_cast<ByteOffset>(static_cast<std::int64_t>(o) + m_deltaBefore[m + 1]);
    }

    AnchorSet::Id AnchorSet::Add(Anchor a)
    {
        ++m_count;
        if (!m_free.empty())
        {
            const Id id = m_free.back();
            m_free.pop_back();
            m_slots[id] = a;
            m_live[id] = true;
            return id;
        }
        m_slots.push_back(a);
        m_live.push_back(true);
        return static_cast<Id>(m_slots.size() - 1);
    }

    void AnchorSet::Remove(Id id)
    {
        if (!Contains(id)) return;
        m_live[id] = false;
        m_free.push_back(id);
        --m_count;
    }

    bool AnchorSet::Contains(Id id) const noexcept { return id < m_slots.size() && m_live[id]; }

    Anchor AnchorSet::Get(Id id) const
    {
        assert(Contains(id));
        return m_slots[id];
    }

    void AnchorSet::Set(Id id, Anchor a)
    {
        assert(Contains(id));
        m_slots[id] = a;
    }

    void AnchorSet::Clear() noexcept
    {
        m_slots.clear();
        m_live.clear();
        m_free.clear();
        m_count = 0;
    }

    void AnchorSet::Shift(std::span<const EditShift> edits)
    {
        if (edits.empty() || m_count == 0) return;
        const EditShiftMap map(edits);
        for (std::size_t i = 0; i < m_slots.size(); ++i)
            if (m_live[i]) m_slots[i].offset = map.Map(m_slots[i].offset, m_slots[i].bias);
    }
}
