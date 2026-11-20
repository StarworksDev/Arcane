#include <catch2/catch_test_macros.hpp>

#include "Helpers/TextGrammarFixtures.hpp"
#include "Helpers/TextHighlightFixtures.hpp"
#include <Arcane/Text/Core/FoldModel.hpp>
#include <Arcane/Text/Core/TextBuffer.hpp>
#include <Arcane/Text/Syntax/FoldMarkers.hpp>

#include <memory>
#include <vector>

using namespace Arcane::Text;
using namespace Arcane::Test;

namespace
{
    TokenLookup Markers(std::vector<FoldMarker> marks)
    {
        auto rows = std::make_shared<std::vector<LineTokens>>(marks.size());
        for (std::size_t i = 0; i < marks.size(); ++i) (*rows)[i].foldMarker = marks[i];
        return [rows](std::uint32_t r) -> const LineTokens* { return r < rows->size() ? &(*rows)[r] : nullptr; };
    }
}

TEST_CASE("ComputeMarkerFolds: nesting, unmatched ends, unclosed begins, missing rows", "[text-fold]")
{
    using enum FoldMarker;
    const auto folds = ComputeMarkerFolds(9, Markers({ Begin, None, Begin, None, End, End, End, Begin, None }));
    REQUIRE(folds.size() == 2u);
    CHECK(folds[0] == MarkerFold{ 0, 5 });
    CHECK(folds[1] == MarkerFold{ 2, 4 });   // sorted by beginRow
    CHECK(ComputeMarkerFolds(3, [](std::uint32_t) -> const LineTokens* { return nullptr; }).empty());
}

TEST_CASE("FoldModel: FoldableAt prefers the marker region, else the indentation region", "[text-fold]")
{
    TextBuffer buffer(Rope::FromUtf8("// region A\nx\ny\n// endregion\nz"));
    const Rope& rope = buffer.Text();
    FoldModel folds;
    CHECK_FALSE(folds.FoldableAt(rope, 0, 4).has_value());   // flat indentation, no markers: not foldable
    folds.SetMarkerFolds({ { 0, 3 } });
    CHECK(folds.MarkerFoldEnd(0) == 3u);
    CHECK(folds.FoldableAt(rope, 0, 4) == FoldRange{ 0, 3 });   // hides rows 1..3, the end marker with them
    CHECK_FALSE(folds.MarkerFoldEnd(1).has_value());
    CHECK_FALSE(folds.FoldableAt(rope, 1, 4).has_value());
    REQUIRE(folds.MarkerFolds().size() == 1u);

    folds.SetMarkerFolds({ { 0, 9 } });                        // a stale marker past the last row
    CHECK_FALSE(folds.FoldableAt(rope, 0, 4).has_value());     // ignored until the next refresh

    TextBuffer indented(Rope::FromUtf8("a\n  b\n  c\nd"));
    FoldModel plain;
    CHECK(plain.FoldableAt(indented.Text(), 0, 4) == FoldRange{ 0, 2 });   // TE1's indentation rule
    CHECK(plain.FoldableAt(indented.Text(), 0, 4) == FoldModel::IndentRegionAt(indented.Text(), 0, 4));
}

TEST_CASE("RefreshMarkerFolds: recomputes from the highlight cache only when its content changed", "[text-fold]")
{
    ScopeTable scopes;
    const GrammarSnapshot g = CompileTestGrammar(kBlockyGrammar, scopes);
    FakeHighlightText text("// region Lighting\nx 1\n  // region inner\n  y 2\n  // endregion\n// endregion\nz");
    MatchScratch ui{ RegexLimits{} };
    HighlightCache::Services s;
    s.uiScratch = &ui;
    SyntaxLimits l;
    l.syncCatchUpLines = 1000;
    HighlightCache cache(text, g, s, l);
    FoldModel folds;
    std::uint64_t seen = 0;
    cache.BeginFrame(0, 6);
    for (std::uint32_t r = 0; r < 7; ++r) (void)cache.Line(r);
    CHECK(RefreshMarkerFolds(folds, cache, seen));
    REQUIRE(folds.MarkerFolds().size() == 2u);
    CHECK(folds.MarkerFolds()[0] == MarkerFold{ 0, 5 });
    CHECK(folds.MarkerFolds()[1] == MarkerFold{ 2, 4 });
    CHECK_FALSE(RefreshMarkerFolds(folds, cache, seen));   // nothing changed
    const Rope rope = text.Snapshot().rope;
    CHECK(folds.FoldableAt(rope, 0, 4) == FoldRange{ 0, 5 });   // the outer region, end marker included
    CHECK(folds.FoldableAt(rope, 2, 4) == FoldRange{ 2, 4 });
}

// CARRY (TE1-12 -> TE3-19): marker folds are source-aware. A marker refresh
// replaces only the marker REGIONS (what FoldableAt offers); it never folds,
// unfolds or replaces folded state, so a manual (vim zf / gutter) fold on a
// marker header survives every refresh -- including one where the markers vanish.
TEST_CASE("RefreshMarkerFolds: a manual fold on a marker header survives every refresh", "[text-fold]")
{
    ScopeTable scopes;
    const GrammarSnapshot g = CompileTestGrammar(kBlockyGrammar, scopes);
    FakeHighlightText text("// region Lighting\nx 1\n  // region inner\n  y 2\n  // endregion\n// endregion\nz");
    MatchScratch ui{ RegexLimits{} };
    HighlightCache::Services s;
    s.uiScratch = &ui;
    SyntaxLimits l;
    l.syncCatchUpLines = 1000;
    HighlightCache cache(text, g, s, l);
    const auto tokenizeAll = [&] {
        cache.BeginFrame(0, text.Rows() - 1);
        for (std::uint32_t r = 0; r < text.Rows(); ++r) (void)cache.Line(r);
    };

    FoldModel folds;
    std::uint64_t seen = 0;
    {
        const Rope rope = text.Snapshot().rope;
        REQUIRE(folds.Fold(rope, FoldRange{ 0, 2 }, FoldSource::Manual));   // the user's own fold on the outer region's header
    }

    tokenizeAll();
    REQUIRE(RefreshMarkerFolds(folds, cache, seen));                     // markers arrive: regions { 0, 5 }, { 2, 4 }
    REQUIRE(folds.MarkerFoldEnd(0) == 5u);
    {
        const Rope rope = text.Snapshot().rope;
        CHECK(folds.Folded(rope) == std::vector<FoldRange>{ { 0, 2 } });   // still the manual range, not the marker's { 0, 5 }
        CHECK(folds.IsFoldedAt(rope, 0));
    }

    text.Insert(text.RowEnd(6), "\nw 3");                                // content changes: the refresh recomputes again
    tokenizeAll();
    CHECK(RefreshMarkerFolds(folds, cache, seen));
    {
        const Rope rope = text.Snapshot().rope;
        CHECK(folds.Folded(rope) == std::vector<FoldRange>{ { 0, 2 } });
    }

    // The outer begin marker is gone. Same byte length and the insert above sits
    // past every anchor, so the fold needs no EditShift (the fake feeds none).
    text.Replace({ text.RowStart(0), text.RowStart(0) + 2 }, "xx");
    tokenizeAll();
    CHECK(RefreshMarkerFolds(folds, cache, seen));
    CHECK_FALSE(folds.MarkerFoldEnd(0).has_value());
    {
        const Rope rope = text.Snapshot().rope;
        CHECK(folds.Folded(rope) == std::vector<FoldRange>{ { 0, 2 } });   // the manual fold never depended on the markers
    }

    CHECK(folds.UnfoldSource(FoldSource::Marker) == 0u);                 // it is still a Manual fold ...
    CHECK(folds.UnfoldSource(FoldSource::Manual) == 1u);                 // ... and only a Manual unfold removes it
    CHECK(folds.Count() == 0u);
}

TEST_CASE("FoldModel: FoldReplace::SameSource never replaces another source's fold on the same header", "[text-fold]")
{
    const Rope rope = Rope::FromUtf8("// region A\nx\ny\n// endregion\nz");
    FoldModel folds;
    REQUIRE(folds.Fold(rope, FoldRange{ 0, 1 }, FoldSource::Manual));

    CHECK_FALSE(folds.Fold(rope, FoldRange{ 0, 3 }, FoldSource::Marker, FoldReplace::SameSource));   // the manual fold holds the header
    CHECK(folds.Folded(rope) == std::vector<FoldRange>{ { 0, 1 } });
    CHECK(folds.Count() == 1u);

    CHECK(folds.Fold(rope, FoldRange{ 1, 3 }, FoldSource::Marker, FoldReplace::SameSource));   // a free header folds as usual
    CHECK(folds.Fold(rope, FoldRange{ 1, 2 }, FoldSource::Marker, FoldReplace::SameSource));   // and a same-source fold is replaced
    CHECK(folds.Folded(rope) == std::vector<FoldRange>{ { 0, 1 }, { 1, 2 } });
    CHECK(folds.Count() == 2u);
    CHECK_FALSE(folds.Fold(rope, FoldRange{ 4, 4 }, FoldSource::Marker, FoldReplace::SameSource));   // nothing would hide

    // The TE1 overload keeps its rule: it replaces a same-header fold of ANY source.
    CHECK(folds.Fold(rope, FoldRange{ 0, 3 }, FoldSource::Marker));
    CHECK(folds.Folded(rope) == std::vector<FoldRange>{ { 0, 3 }, { 1, 2 } });

    CHECK(folds.UnfoldSource(FoldSource::Manual) == 0u);
    CHECK(folds.UnfoldSource(FoldSource::Marker) == 2u);
    CHECK(folds.Count() == 0u);
    CHECK(folds.UnfoldSource(FoldSource::Marker) == 0u);
}
