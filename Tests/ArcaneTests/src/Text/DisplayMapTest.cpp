// DisplayMap (text-editor spec s3.6, s11.1): buffer row <-> display row under
// random folds -- and random fold/unfold/edit sequences through FoldModel --
// equals a brute-force model.

#include <catch2/catch_test_macros.hpp>
#include <rapidcheck.h>
#include <rapidcheck/catch.h>

#include <Arcane/Text/Core/DisplayMap.hpp>
#include <Arcane/Text/Core/FoldModel.hpp>

#include <algorithm>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

using namespace Arcane::Text;

namespace
{
    // The model: a hidden flag per row, the visible rows in order.
    void CheckAgainstBruteForce(const DisplayMap& map, std::span<const FoldRange> folds, std::uint32_t rows)
    {
        std::vector<bool> hidden(rows, false);
        for (const FoldRange& f : folds)
            if (f.lastRow > f.headerRow)
                for (std::uint32_t r = f.headerRow + 1; r <= std::min(f.lastRow, rows - 1); ++r) hidden[r] = true;
        std::vector<std::uint32_t> visible;
        for (std::uint32_t r = 0; r < rows; ++r)
            if (!hidden[r]) visible.push_back(r);
        RC_ASSERT(map.BufferRowCount() == rows);
        RC_ASSERT(map.DisplayRowCount() == visible.size());
        for (std::uint32_t d = 0; d < visible.size(); ++d) RC_ASSERT(map.DisplayRowToBuffer(d) == visible[d]);
        RC_ASSERT(map.DisplayRowToBuffer(static_cast<std::uint32_t>(visible.size()) + 5) == visible.back());
        for (std::uint32_t r = 0; r < rows; ++r)
        {
            RC_ASSERT(map.IsHidden(r) == hidden[r]);
            const auto at = std::upper_bound(visible.begin(), visible.end(), r) - visible.begin() - 1;
            RC_ASSERT(map.BufferRowToDisplay(r) == static_cast<std::uint32_t>(at));
            RC_ASSERT(map.VisibleAtOrBefore(r) == visible[static_cast<std::size_t>(at)]);
        }
    }
}

TEST_CASE("DisplayMap: hidden rows map to their header; display rows skip them", "[text-display]")
{
    DisplayMap map;
    const std::vector<FoldRange> folds{ { 1, 3 }, { 6, 7 } };   // rows 0..9: hide 2,3 and 7
    map.SetFolds(folds, 10);
    CHECK(map.DisplayRowCount() == 7u);
    CHECK(map.BufferRowToDisplay(2) == 1u);
    CHECK(map.BufferRowToDisplay(4) == 2u);
    CHECK(map.BufferRowToDisplay(8) == 5u);    // visible: 0 1 4 5 6 8 9
    CHECK(map.DisplayRowToBuffer(2) == 4u);
    CHECK(map.DisplayRowToBuffer(5) == 8u);
    CHECK(map.DisplayRowToBuffer(6) == 9u);
    CHECK(map.IsHidden(7));
    CHECK(map.FoldAt(1) == FoldRange{ 1, 3 });
    CHECK_FALSE(map.FoldAt(2).has_value());
    REQUIRE(map.HiddenRuns().size() == 2u);
    DisplayMap none;
    none.SetFolds({}, 0);
    CHECK(none.DisplayRowCount() == 1u);   // an empty buffer still has one row
}

TEST_CASE("DisplayMap: random folds equal the brute-force model", "[text-display]")
{
    rc::prop("mapping == brute force", [] {
        const auto rows = *rc::gen::inRange<std::uint32_t>(1, 60);
        std::vector<FoldRange> folds;
        const auto n = *rc::gen::inRange(0, 8);
        for (int i = 0; i < n; ++i)
        {
            const auto h = *rc::gen::inRange<std::uint32_t>(0, rows);
            folds.push_back({ h, *rc::gen::inRange<std::uint32_t>(h, rows + 3) });   // overlapping, nested, oversized, empty
        }
        DisplayMap map;
        map.SetFolds(folds, rows);
        CheckAgainstBruteForce(map, folds, rows);
    });
}

TEST_CASE("DisplayMap: fold/unfold/edit sequences through FoldModel equal the brute-force model", "[text-display]")
{
    rc::prop("FoldModel::Folded after edits -> DisplayMap == brute force", [] {
        std::string text;
        const auto lines = *rc::gen::inRange(1, 30);
        for (int i = 0; i < lines; ++i) text += std::string(static_cast<std::size_t>(*rc::gen::inRange(0, 4)), 'a') + "\n";
        Rope rope = Rope::FromUtf8(text, 8);
        FoldModel folds;
        const int steps = *rc::gen::inRange(1, 25);
        for (int s = 0; s < steps; ++s)
        {
            const int what = *rc::gen::inRange(0, 4);
            const std::uint32_t rows = rope.LineCount();
            if (what == 0)
            {
                const auto h = *rc::gen::inRange<std::uint32_t>(0, rows);
                folds.Fold(rope, { h, *rc::gen::inRange<std::uint32_t>(h, rows) }, FoldSource::Manual);
            }
            else if (what == 1)
            {
                folds.Unfold(rope, *rc::gen::inRange<std::uint32_t>(0, rows));
            }
            else
            {
                const auto b = *rc::gen::inRange<ByteOffset>(0, rope.Size() + 1);
                const auto e = *rc::gen::inRange<ByteOffset>(b, rope.Size() + 1);
                static const char* const inserts[] = { "", "x", "\n", "y\nz\n", "\n\n" };
                const std::string ins = inserts[*rc::gen::inRange(0, 5)];
                const EditShift shift{ b, e, ins.size() };
                rope = rope.Replace({ b, e }, ins);
                folds.OnEdits(std::span(&shift, 1));
            }
            const std::vector<FoldRange> resolved = folds.Folded(rope);
            for (const FoldRange& f : resolved)
            {
                RC_ASSERT(f.headerRow < f.lastRow);
                RC_ASSERT(f.lastRow < rope.LineCount());
            }
            DisplayMap map;
            map.SetFolds(resolved, rope.LineCount());
            CheckAgainstBruteForce(map, resolved, rope.LineCount());
        }
    });
}

TEST_CASE("DisplayMap: nested folds hide the union once", "[text-display]")
{
    DisplayMap map;
    const std::vector<FoldRange> folds{ { 1, 8 }, { 3, 5 }, { 2, 4 } };   // inner folds sit inside { 1, 8 }
    map.SetFolds(folds, 12);
    REQUIRE(map.HiddenRuns().size() == 1u);
    CHECK(map.HiddenRuns()[0].first == 2u);
    CHECK(map.HiddenRuns()[0].last == 8u);
    CHECK(map.DisplayRowCount() == 5u);   // visible: 0 1 9 10 11
    CHECK(map.DisplayRowToBuffer(2) == 9u);
    CHECK(map.BufferRowToDisplay(5) == 1u);
    CheckAgainstBruteForce(map, folds, 12);
}

TEST_CASE("DisplayMap: crossing folds hide each fold's rows without double counting", "[text-display]")
{
    DisplayMap map;
    const std::vector<FoldRange> folds{ { 1, 5 }, { 3, 8 } };   // hides 2..5 and 4..8: they cross at 4..5
    map.SetFolds(folds, 12);
    REQUIRE(map.HiddenRuns().size() == 1u);
    CHECK(map.HiddenRuns()[0].first == 2u);
    CHECK(map.HiddenRuns()[0].last == 8u);
    CHECK(map.DisplayRowCount() == 5u);   // 7 hidden rows, counted once
    CHECK(map.IsHidden(3));   // a header inside another fold's run is itself hidden
    CheckAgainstBruteForce(map, folds, 12);

    const std::vector<FoldRange> adjacent{ { 0, 2 }, { 2, 4 } };   // hides 1..2 and 3..4: adjacent runs merge
    map.SetFolds(adjacent, 8);
    REQUIRE(map.HiddenRuns().size() == 1u);
    CheckAgainstBruteForce(map, adjacent, 8);
}
