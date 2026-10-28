// FoldModel (text-editor spec s4.6): indentation regions (closing row visible,
// tabs to tab stops), manual folds anchored through edits.

#include <catch2/catch_test_macros.hpp>
#include <rapidcheck.h>
#include <rapidcheck/catch.h>

#include <Arcane/Text/Core/FoldModel.hpp>

#include <string>
#include <vector>

using namespace Arcane::Text;

namespace
{
    const char* kJson =
        "{\n"            // 0
        "  \"a\": {\n"   // 1
        "    \"b\": 1\n" // 2
        "  },\n"         // 3
        "\n"             // 4
        "  \"c\": 2\n"   // 5
        "}";             // 6
}

TEST_CASE("FoldModel: indentation regions keep the closing row visible", "[text-fold]")
{
    const Rope r = Rope::FromUtf8(kJson);
    CHECK(FoldModel::IndentRegions(r, 4) == std::vector<FoldRange>{ { 0, 5 }, { 1, 2 } });
    CHECK(FoldModel::IndentRegionAt(r, 0, 4) == FoldRange{ 0, 5 });
    CHECK(FoldModel::IndentRegionAt(r, 1, 4) == FoldRange{ 1, 2 });
    CHECK_FALSE(FoldModel::IndentRegionAt(r, 2, 4).has_value());
    CHECK_FALSE(FoldModel::IndentRegionAt(r, 4, 4).has_value());   // blank
    CHECK_FALSE(FoldModel::IndentRegionAt(r, 6, 4).has_value());   // last row
}

TEST_CASE("FoldModel: a tab indents to the next tab stop", "[text-fold]")
{
    const Rope r = Rope::FromUtf8("a\n\tb\n    c\nd");
    CHECK(FoldModel::IndentColumns("\tb", 4) == 4u);
    CHECK(FoldModel::IndentColumns("  \tb", 4) == 4u);
    CHECK(FoldModel::IndentColumns("  \tb", 8) == 8u);
    CHECK(FoldModel::IndentRegionAt(r, 0, 4) == FoldRange{ 0, 2 });
    CHECK_FALSE(FoldModel::IndentRegionAt(r, 1, 4).has_value());   // "    c" is not deeper than "\tb" at tab 4
    CHECK(FoldModel::IndentRegionAt(r, 1, 2) == FoldRange{ 1, 2 }); // at tab 2 it is
}

TEST_CASE("FoldModel: folds ride their anchors through edits", "[text-fold]")
{
    Rope r = Rope::FromUtf8(kJson);
    FoldModel folds;
    REQUIRE(folds.Fold(r, { 1, 2 }, FoldSource::Indent));
    CHECK_FALSE(folds.Fold(r, { 3, 3 }, FoldSource::Manual));   // nothing to hide
    CHECK(folds.IsFoldedAt(r, 1));
    // Two lines inserted above: the fold moves down two rows.
    const EditShift above{ 0, 0, 4 };
    r = r.Replace({ 0, 0 }, "x\ny\n");
    folds.OnEdits(std::span(&above, 1));
    CHECK(folds.Folded(r) == std::vector<FoldRange>{ { 3, 4 } });
    // An edit inside the hidden row keeps it.
    const ByteOffset inside = r.LineStart(4) + 4;
    const EditShift typed{ inside, inside, 3 };
    r = r.Replace({ inside, inside }, "zzz");
    folds.OnEdits(std::span(&typed, 1));
    CHECK(folds.Folded(r) == std::vector<FoldRange>{ { 3, 4 } });
    // Unfold by a hidden row.
    CHECK(folds.Unfold(r, 4));
    CHECK(folds.Count() == 0u);
    // A fold whose rows collapse into its header becomes invalid and is pruned.
    REQUIRE(folds.Fold(r, { 3, 4 }, FoldSource::Manual));
    const ByteRange joined{ r.LineEnd(3), r.LineEnd(4) };
    const EditShift join{ joined.begin, joined.end, 0 };
    r = r.Replace(joined, "");
    folds.OnEdits(std::span(&join, 1));
    CHECK(folds.Folded(r).empty());
    folds.Prune(r);
    CHECK(folds.Count() == 0u);
}

TEST_CASE("FoldModel: the one-pass region scan equals IndentRegionAt on every row", "[text-fold]")
{
    rc::prop("IndentRegions == brute force", [] {
        std::string text;
        const auto rows = *rc::gen::inRange(1, 40);
        for (int i = 0; i < rows; ++i)
        {
            if (i > 0) text += '\n';
            if (*rc::gen::inRange(0, 5) == 0) continue;   // a blank row
            const auto depth = *rc::gen::inRange(0, 4);
            for (int d = 0; d < depth; ++d) text += (*rc::gen::inRange(0, 3) == 0) ? "\t" : "  ";
            text += 'x';
        }
        const Rope r = Rope::FromUtf8(text, 8);
        std::vector<FoldRange> brute;
        for (std::uint32_t row = 0; row < r.LineCount(); ++row)
            if (const auto f = FoldModel::IndentRegionAt(r, row, 4)) brute.push_back(*f);
        RC_ASSERT(FoldModel::IndentRegions(r, 4) == brute);
    });
}

TEST_CASE("FoldModel: UnfoldInnermost opens only the innermost fold at a row", "[text-fold]")
{
    const Rope r = Rope::FromUtf8(kJson);
    FoldModel folds;
    REQUIRE(folds.Fold(r, { 0, 5 }, FoldSource::Indent));
    REQUIRE(folds.Fold(r, { 1, 2 }, FoldSource::Indent));
    REQUIRE(folds.Count() == 2u);

    // Row 2 is hidden by both: only the inner fold (header 1) opens; the outer stays folded.
    CHECK(folds.UnfoldInnermost(r, 2));
    CHECK(folds.Folded(r) == std::vector<FoldRange>{ { 0, 5 } });
    CHECK(folds.IsFoldedAt(r, 0));
    CHECK_FALSE(folds.IsFoldedAt(r, 1));

    // Row 1 heads the inner fold and is hidden by the outer: the inner one is the innermost.
    REQUIRE(folds.Fold(r, { 1, 2 }, FoldSource::Manual));
    CHECK(folds.UnfoldInnermost(r, 1));
    CHECK(folds.Folded(r) == std::vector<FoldRange>{ { 0, 5 } });

    // The header row of the outer fold opens it; then nothing is left at that row.
    CHECK(folds.UnfoldInnermost(r, 0));
    CHECK(folds.Count() == 0u);
    CHECK_FALSE(folds.UnfoldInnermost(r, 0));
    CHECK_FALSE(folds.UnfoldInnermost(r, 6));   // no fold heads or hides the last row

    // Unfold, by contrast, opens every fold at the row.
    REQUIRE(folds.Fold(r, { 0, 5 }, FoldSource::Indent));
    REQUIRE(folds.Fold(r, { 1, 2 }, FoldSource::Indent));
    CHECK(folds.Unfold(r, 2));
    CHECK(folds.Count() == 0u);
}
