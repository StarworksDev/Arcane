// Anchors (text-editor spec s3.2): the bias rules at edit boundaries, batched
// edits against a one-edit-at-a-time model, and AnchorSet bookkeeping.

#include <catch2/catch_test_macros.hpp>
#include <rapidcheck.h>
#include <rapidcheck/catch.h>

#include <Arcane/Text/Core/Anchor.hpp>

#include <vector>

using namespace Arcane::Text;

namespace
{
    // The single-edit rule, applied to one edit.
    ByteOffset ModelOne(ByteOffset o, Bias bias, const EditShift& e)
    {
        if (o < e.begin) return o;
        if (o == e.begin || o < e.end) return bias == Bias::Left ? e.begin : e.begin + e.newLength;
        return o + e.newLength - (e.end - e.begin);
    }

    // Edits applied one at a time from the LAST to the first, each in pre-edit
    // coordinates: a later edit never moves an earlier one's offsets.
    ByteOffset Model(ByteOffset o, Bias bias, const std::vector<EditShift>& edits)
    {
        for (auto it = edits.rbegin(); it != edits.rend(); ++it) o = ModelOne(o, bias, *it);
        return o;
    }
}

TEST_CASE("Anchor: bias at an insertion point", "[text-anchor]")
{
    const std::vector<EditShift> ins{ { 5, 5, 2 } };   // "XY" inserted at 5
    CHECK(ShiftOffset(4, Bias::Left, ins) == 4u);
    CHECK(ShiftOffset(5, Bias::Left, ins) == 5u);
    CHECK(ShiftOffset(5, Bias::Right, ins) == 7u);
    CHECK(ShiftOffset(6, Bias::Left, ins) == 8u);
}

TEST_CASE("Anchor: deletion and replacement collapse to the edit's edges", "[text-anchor]")
{
    const std::vector<EditShift> del{ { 3, 6, 0 } };
    CHECK(ShiftOffset(3, Bias::Left, del) == 3u);
    CHECK(ShiftOffset(3, Bias::Right, del) == 3u);
    CHECK(ShiftOffset(4, Bias::Left, del) == 3u);
    CHECK(ShiftOffset(4, Bias::Right, del) == 3u);
    CHECK(ShiftOffset(6, Bias::Left, del) == 3u);
    CHECK(ShiftOffset(7, Bias::Right, del) == 4u);
    const std::vector<EditShift> rep{ { 3, 6, 2 } };
    CHECK(ShiftOffset(3, Bias::Left, rep) == 3u);
    CHECK(ShiftOffset(3, Bias::Right, rep) == 5u);
    CHECK(ShiftOffset(4, Bias::Left, rep) == 3u);
    CHECK(ShiftOffset(4, Bias::Right, rep) == 5u);
    CHECK(ShiftOffset(6, Bias::Left, rep) == 5u);
    CHECK(ShiftOffset(9, Bias::Left, rep) == 8u);
}

TEST_CASE("Anchor: a batch maps like one edit at a time", "[text-anchor]")
{
    const std::vector<EditShift> batch{ { 1, 2, 0 }, { 5, 5, 2 } };
    CHECK(ShiftOffset(5, Bias::Left, batch) == 4u);
    CHECK(ShiftOffset(5, Bias::Right, batch) == 6u);
    rc::prop("EditShiftMap == sequential model", [] {
        std::vector<EditShift> edits;
        ByteOffset at = 0;
        const int n = *rc::gen::inRange(1, 6);
        for (int i = 0; i < n; ++i)
        {
            // Strictly increasing begins; a non-empty edit may be touched by the next one.
            const ByteOffset minGap = (i > 0 && edits.back().end == edits.back().begin) ? 1 : 0;
            const ByteOffset begin = at + *rc::gen::inRange<ByteOffset>(minGap, 6);
            const ByteOffset end = begin + *rc::gen::inRange<ByteOffset>(0, 5);
            edits.push_back({ begin, end, *rc::gen::inRange<ByteOffset>(0, 5) });
            at = end;
        }
        const EditShiftMap map(edits);
        for (ByteOffset o = 0; o <= at + 3; ++o)
        {
            RC_ASSERT(map.Map(o, Bias::Left) == Model(o, Bias::Left, edits));
            RC_ASSERT(map.Map(o, Bias::Right) == Model(o, Bias::Right, edits));
        }
    });
}

TEST_CASE("AnchorSet: ids are stable, removed ids are reused, Shift moves live anchors only", "[text-anchor]")
{
    AnchorSet set;
    const AnchorSet::Id a = set.Add({ 10, Bias::Left });
    const AnchorSet::Id b = set.Add({ 10, Bias::Right });
    const AnchorSet::Id c = set.Add({ 20, Bias::Left });
    CHECK(set.Size() == 3u);
    set.Remove(b);
    CHECK_FALSE(set.Contains(b));
    CHECK(set.Size() == 2u);
    const AnchorSet::Id d = set.Add({ 0, Bias::Right });
    CHECK(d == b);   // the freed slot
    const std::vector<EditShift> ins{ { 10, 10, 4 } };
    set.Shift(ins);
    CHECK(set.Get(a).offset == 10u);
    CHECK(set.Get(c).offset == 24u);
    CHECK(set.Get(d).offset == 0u);
    set.Set(a, { 3, Bias::Right });
    CHECK(set.Get(a) == Anchor{ 3, Bias::Right });
    std::size_t visited = 0;
    set.ForEach([&](AnchorSet::Id, const Anchor&) { ++visited; });
    CHECK(visited == 3u);
    set.Clear();
    CHECK(set.Size() == 0u);
}
