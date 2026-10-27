// Selections (text-editor spec s3.4, s11.1): merge rules, primary = newest,
// direction, MoveWith family, edits from other views, the pending drag.

#include <catch2/catch_test_macros.hpp>

#include <Arcane/Text/Core/Selection.hpp>

#include <vector>

using namespace Arcane::Text;

namespace
{
    Selection Sel(std::uint32_t id, ByteOffset anchor, ByteOffset head) { return { id, anchor, head, std::nullopt }; }
}

TEST_CASE("SelectionSet: merge rules", "[text-selection]")
{
    struct Row { const char* name; std::vector<Selection> in; std::vector<ByteRange> out; };
    const std::vector<Row> rows = {
        { "two cursors at one offset merge", { Sel(1, 3, 3), Sel(2, 3, 3) }, { { 3, 3 } } },
        { "a cursor at a selection's end merges", { Sel(1, 1, 4), Sel(2, 4, 4) }, { { 1, 4 } } },
        { "a cursor at a selection's start merges", { Sel(1, 2, 2), Sel(2, 2, 5) }, { { 2, 5 } } },
        { "non-empty selections that only touch stay apart", { Sel(1, 1, 4), Sel(2, 4, 6) }, { { 1, 4 }, { 4, 6 } } },
        { "overlap merges", { Sel(1, 1, 4), Sel(2, 3, 6) }, { { 1, 6 } } },
        { "a chain merges into one", { Sel(1, 1, 3), Sel(2, 2, 5), Sel(3, 5, 5), Sel(4, 4, 8) }, { { 1, 8 } } },
        { "disjoint stay sorted", { Sel(1, 9, 9), Sel(2, 1, 2) }, { { 1, 2 }, { 9, 9 } } },
    };
    for (const Row& r : rows)
    {
        INFO(r.name);
        const SelectionSet set(r.in);
        REQUIRE(set.Size() == r.out.size());
        for (std::size_t i = 0; i < r.out.size(); ++i) CHECK(set.All()[i].Range() == r.out[i]);
    }
}

TEST_CASE("SelectionSet: the newest selection is primary and survives a merge with its id and direction", "[text-selection]")
{
    SelectionSet set(std::vector<Selection>{ Sel(1, 10, 10) });
    const std::uint32_t id = set.Add(5, 2);   // reversed, newest
    CHECK(set.Primary().id == id);
    CHECK(set.Primary().Reversed());
    set.Add(3, 3);                            // a cursor inside it: merges, and the newer id wins
    REQUIRE(set.Size() == 2u);
    CHECK(set.Primary().Range() == ByteRange{ 2, 5 });
    CHECK(set.Primary().Reversed());          // direction of the newer NON-EMPTY selection
    CHECK(set.PrimaryIndex() == 0u);
}

TEST_CASE("SelectionSet: MoveWith, MoveHeadsWith and MoveCursorsWith", "[text-selection]")
{
    SelectionSet set(std::vector<Selection>{ Sel(1, 2, 2), Sel(2, 6, 8) });
    set.MoveHeadsWith([](ByteOffset head, std::optional<std::uint32_t>) { return std::pair{ head + 1, std::optional<std::uint32_t>(7) }; });
    CHECK(set.All()[0].Range() == ByteRange{ 2, 3 });
    CHECK(set.All()[1].Range() == ByteRange{ 6, 9 });
    CHECK(set.All()[1].goalColumn == 7u);
    set.MoveCursorsWith([](ByteOffset head, std::optional<std::uint32_t> g) { return std::pair{ head, g }; });
    CHECK(set.All()[0].Empty());
    CHECK(set.All()[1].head == 9u);
    set.MoveWith([](Selection& s) { s.anchor = 0; });   // everything now overlaps: one selection
    CHECK(set.Size() == 1u);
}

TEST_CASE("SelectionSet: edits from another view never grow a selection; cursors move with insertions", "[text-selection]")
{
    SelectionSet set(std::vector<Selection>{ Sel(1, 2, 2), Sel(2, 5, 8) });
    set.ApplyEdits(std::vector<EditShift>{ { 2, 2, 3 }, { 5, 5, 1 }, { 8, 8, 1 } });
    CHECK(set.All()[0].head == 5u);                        // cursor (Right) after "xxx"
    CHECK(set.All()[1].Range() == ByteRange{ 9, 12 });     // the selection did not take the insertions at its edges
    SelectionSet swallowed(std::vector<Selection>{ Sel(1, 5, 8) });
    swallowed.ApplyEdits(std::vector<EditShift>{ { 4, 9, 2 } });
    CHECK(swallowed.All()[0].Empty());
    CHECK(swallowed.All()[0].head == 6u);
}

TEST_CASE("SelectionSet: a pending drag selection merges on release", "[text-selection]")
{
    SelectionSet set(std::vector<Selection>{ Sel(1, 1, 1), Sel(2, 20, 20) });
    set.SetPending(15, 25);
    CHECK(set.Size() == 2u);
    CHECK(set.AllWithPending().size() == 2u);   // the drawn view already merges 20 into [15, 25)
    set.SetPending(15, 30);
    REQUIRE(set.Pending().has_value());
    CHECK(set.Pending()->head == 30u);
    set.CommitPending();
    CHECK_FALSE(set.Pending().has_value());
    REQUIRE(set.Size() == 2u);
    CHECK(set.All()[1].Range() == ByteRange{ 15, 30 });
    CHECK(set.Primary().Range() == ByteRange{ 15, 30 });   // the drag is the newest
}

TEST_CASE("SelectionSet: defaults, SetSingle and ClampTo", "[text-selection]")
{
    SelectionSet set;
    REQUIRE(set.Size() == 1u);
    CHECK(set.Primary().head == 0u);
    set.SetSingle(4, 9);
    CHECK(set.Size() == 1u);
    CHECK(set.Primary().Range() == ByteRange{ 4, 9 });
    set.ClampTo(6);
    CHECK(set.Primary().Range() == ByteRange{ 4, 6 });
    CHECK(SelectionSet::Cursor(3).Primary().head == 3u);
}
