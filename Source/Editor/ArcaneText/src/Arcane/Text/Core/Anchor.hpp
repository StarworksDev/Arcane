#pragma once

// Anchors (spec s3.2): an offset that survives edits. Everything that must
// outlive an edit -- selections in other views, vim marks, folds, bookmarks --
// shifts through these rules. Search matches are never anchors (s3.2): they
// are recomputed per snapshot instead.
//
// For one replaced range [b, e) with n new bytes:
//   o <  b              -> o
//   o == b or b < o < e -> Left: b, Right: b + n   (b == e is a pure insertion)
//   o >= e (e > b)      -> o + n - (e - b)

#include <Arcane/Modules/ArcaneTextApi.hpp>
#include <Arcane/Text/Core/TextTypes.hpp>

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace Arcane::Text
{
    struct Anchor
    {
        ByteOffset offset = 0;
        Bias       bias = Bias::Left;

        friend constexpr bool operator==(const Anchor&, const Anchor&) = default;
    };

    // One replaced range of an edit batch, in PRE-edit coordinates. A batch's
    // shifts are sorted by begin, disjoint (end_i <= begin_i+1), and begin at
    // strictly increasing offsets.
    struct EditShift
    {
        ByteOffset begin = 0;
        ByteOffset end = 0;
        ByteOffset newLength = 0;

        friend constexpr bool operator==(const EditShift&, const EditShift&) = default;
    };

    class ARC_TEXT_API EditShiftMap
    {
    public:
        explicit EditShiftMap(std::span<const EditShift> edits);
        [[nodiscard]] ByteOffset Map(ByteOffset offset, Bias bias) const noexcept;

    private:
        std::span<const EditShift> m_edits;
        std::vector<std::int64_t>  m_deltaBefore;   // [i] = net length change of edits [0, i); size = edits + 1
    };

    [[nodiscard]] inline ByteOffset ShiftOffset(ByteOffset offset, Bias bias, std::span<const EditShift> edits)
    {
        return EditShiftMap(edits).Map(offset, bias);
    }

    class ARC_TEXT_API AnchorSet
    {
    public:
        using Id = std::uint32_t;

        Id Add(Anchor a);
        void Remove(Id id);
        [[nodiscard]] bool Contains(Id id) const noexcept;
        [[nodiscard]] Anchor Get(Id id) const;   // id must be live
        void Set(Id id, Anchor a);               // id must be live
        [[nodiscard]] std::size_t Size() const noexcept { return m_count; }
        void Clear() noexcept;
        void Shift(std::span<const EditShift> edits);

        template <class F>
        void ForEach(F&& f) const
        {
            for (Id i = 0; i < static_cast<Id>(m_slots.size()); ++i)
                if (m_live[i]) f(i, m_slots[i]);
        }

    private:
        std::vector<Anchor> m_slots;
        std::vector<bool>   m_live;
        std::vector<Id>     m_free;
        std::size_t         m_count = 0;
    };
}
