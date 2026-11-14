// Text editor TE2-11 (spec s5.1, s3.5): cluster widths (tabs to the next stop,
// invalid bytes and control characters as hex boxes, combining marks inside
// their cluster), the x-prefix checkpoints, column <-> x through them, and the
// cache surviving edits to other rows.
#include <catch2/catch_test_macros.hpp>
#include <rapidcheck.h>
#include <rapidcheck/catch.h>

#include "TextEditor/TextSettings.hpp"
#include "TextEditor/View/TextLayout.hpp"
#include "TextEditor/View/TextModel.hpp"

#include <Arcane/Config/Settings.hpp>

#include <string>
#include <vector>

using namespace Arcane::Editor;
using Arcane::Text::Rope;

namespace
{
    // 10 px per code point, CJK 20, combining marks 0; hex box 24; space 10.
    struct FixedGlyphs final : GlyphAdvances
    {
        float Advance(char32_t cp) const override
        {
            if (cp >= 0x0300 && cp <= 0x036F) return 0.0f;
            if (cp >= 0x4E00 && cp <= 0x9FFF) return 20.0f;
            return 10.0f;
        }
        float HexBoxAdvance() const override { return 24.0f; }
        float SpaceAdvance() const override { return 10.0f; }
    };

    std::vector<LayoutCluster> Clusters(std::string_view line, std::uint32_t tab = 4)
    {
        std::vector<LayoutCluster> out;
        WalkClusters(line, 0, 0.0f, FixedGlyphs{}, tab, [&](const LayoutCluster& c) { out.push_back(c); return true; });
        return out;
    }
}

TEST_CASE("text layout: tabs stop on the grid, invalid bytes and controls are hex boxes, marks join their base", "[text-view]")
{
    const auto a = Clusters("ab\tc");
    REQUIRE(a.size() == 4u);
    CHECK(a[2].kind == ClusterKind::Tab);
    CHECK(a[2].x == 20.0f);
    CHECK(a[2].width == 20.0f);                 // 20 -> the next 40 px stop
    CHECK(a[3].x == 40.0f);
    CHECK(BuildLineLayout("ab\tc", FixedGlyphs{}, 4).width == 50.0f);
    CHECK(Clusters("\t")[0].width == 40.0f);    // a tab at a stop advances a full stop

    const auto b = Clusters("a\xE9" "b");       // an invalid byte: its own cluster, a hex box
    REQUIRE(b.size() == 3u);
    CHECK(b[1].kind == ClusterKind::HexBox);
    CHECK(b[1].length == 1u);
    CHECK(b[1].width == 24.0f);
    CHECK(b[2].x == 34.0f);

    CHECK(Clusters("\x01")[0].kind == ClusterKind::HexBox);   // a control character
    const auto c = Clusters("e\xCC\x81x");      // e + U+0301 combining acute: one cluster
    REQUIRE(c.size() == 2u);
    CHECK(c[0].length == 3u);
    CHECK(c[0].width == 10.0f);
    CHECK(Clusters("\xE4\xB8\xAD")[0].width == 20.0f);       // a wide CJK glyph
}

TEST_CASE("text layout: checkpoints every stride; column <-> x through them", "[text-view]")
{
    const std::string longLine(1000, 'x');
    const LineLayout L = BuildLineLayout(longLine, FixedGlyphs{}, 4);
    CHECK(L.bytes == 1000u);
    CHECK(L.width == 10000.0f);
    CHECK(L.checkpoints.size() == 16u);         // clusters 0, 64, ..., 960
    CHECK(L.checkpoints[3].byte == 3u * kLayoutCheckpointStride);
    CHECK(L.checkpoints[3].x == 10.0f * 3u * kLayoutCheckpointStride);

    const Rope rope = Rope::FromUtf8("first\n" + longLine + "\nlast");
    const FixedGlyphs g;
    LineCursor cur(rope, 1, L, g, 4);
    CHECK(cur.XForColumn(130) == 1300.0f);
    CHECK(cur.XForColumn(5000) == 10000.0f);     // past the end: the line's width
    CHECK(cur.ColumnForX(1304.0f) == 130u);      // nearer the left edge of cluster 130
    CHECK(cur.ColumnForX(1306.0f) == 131u);      // nearer its right edge
    CHECK(cur.ColumnForX(-5.0f) == 0u);
    CHECK(cur.ColumnForX(99999.0f) == 1000u);
    std::vector<std::uint32_t> seen;
    cur.ForEachVisible(2000.0f, 2100.0f, [&](const LayoutCluster& c, std::string_view bytes)
    {
        seen.push_back(c.byte);
        CHECK(bytes == "x");
    });
    REQUIRE(seen.size() == 10u);
    CHECK(seen.front() == 200u);
    CHECK(seen.back() == 209u);
}

TEST_CASE("text layout: ColumnForX inverts XForColumn at every cluster boundary (property)", "[text-view]")
{
    rc::prop("round trip", [] {
        const std::vector<int> picks = *rc::gen::container<std::vector<int>>(rc::gen::inRange(0, 6));
        std::string line;
        for (const int p : picks)
            line += p == 0 ? "a" : p == 1 ? "\t" : p == 2 ? "\xC3\xA9" : p == 3 ? "\xE9" : p == 4 ? "\xE4\xB8\xAD" : "e\xCC\x81";
        const FixedGlyphs g;
        const LineLayout L = BuildLineLayout(line, g, 4);
        const Rope rope = Rope::FromUtf8(line);
        LineCursor cur(rope, 0, L, g, 4);
        float lastX = -1.0f;
        WalkClusters(line, 0, 0.0f, g, 4, [&](const LayoutCluster& c)
        {
            RC_ASSERT(cur.XForColumn(c.byte) == c.x);
            RC_ASSERT(cur.ColumnForX(c.x + 0.25f) == c.byte);
            RC_ASSERT(c.x > lastX);
            lastX = c.x;
            return true;
        });
        RC_ASSERT(cur.XForColumn(L.bytes) == L.width);
    });
}

TEST_CASE("text layout: the cache keeps rows an edit did not touch and shifts the rows below it", "[text-view]")
{
    TextModel model(Rope::FromUtf8("aaaa\nbbbb\ncccc\ndddd"));
    const FixedGlyphs g;
    LineLayoutCache cache;
    cache.Sync(model.buffer, 1, 4);
    const Rope& before = model.buffer.Text();
    for (std::uint32_t row = 0; row < 4; ++row) (void)cache.Get(before, row, g);
    CHECK(cache.Size() == 4u);

    // Insert a new line inside row 1: row 1 is touched, rows 2..3 move down by one.
    {
        Arcane::Text::TextCommands cmds(model.buffer, model.selections, DefaultEditContext(model));
        cmds.SetSelections({ Arcane::Text::Selection{ 0, 7, 7, std::nullopt } });
        cmds.InsertText("X\nY");
    }
    cache.Sync(model.buffer, 1, 4);
    CHECK(cache.Size() == 3u);                   // rows 0, 3, 4 (old 0, 2, 3)
    const Rope& after = model.buffer.Text();
    CHECK(cache.Get(after, 4, g).width == 40.0f);   // old row 3, kept and shifted
    cache.Sync(model.buffer, 2, 4);              // a font change
    CHECK(cache.Size() == 0u);
}

TEST_CASE("text model: owns a buffer built from text and line endings; the display map is synced at once", "[text-view]")
{
    TextModel model(Rope::FromUtf8("a\nb\nc"), Arcane::Text::EolMap(Arcane::Text::Eol::CRLF));
    REQUIRE(model.owned != nullptr);
    CHECK(&model.buffer == model.owned.get());
    CHECK(model.buffer.Eols().Dominant() == Arcane::Text::Eol::CRLF);
    CHECK_FALSE(model.buffer.Dirty());
    CHECK(model.display.DisplayRowCount() == 3u);    // the constructor ran SyncDisplay

    const Arcane::Text::EditContext ctx = DefaultEditContext(model);
    CHECK(ctx.display == &model.display);
    CHECK(ctx.tabSize == Arcane::Settings<TextSettings>().tabSize);
    CHECK(ctx.insertSpaces == Arcane::Settings<TextSettings>().insertSpaces);

    TextModel lf(Rope::FromUtf8("x"));                 // the default EolMap: LF
    CHECK(lf.buffer.Eols().Dominant() == Arcane::Text::Eol::LF);
}

TEST_CASE("text model: two models over one buffer see each other's edits and keep their own selections", "[text-view]")
{
    TextModel first(Rope::FromUtf8("one\ntwo"));
    TextModel second(first.buffer);
    CHECK(second.owned == nullptr);
    CHECK(&second.buffer == &first.buffer);

    {
        Arcane::Text::TextCommands cmds(first.buffer, first.selections, DefaultEditContext(first));
        cmds.SetSelections({ Arcane::Text::Selection{ 0, 3, 3, std::nullopt } });
        cmds.InsertText("!");
    }
    CHECK(second.buffer.Text().ToString() == "one!\ntwo");
    CHECK(second.selections.Primary().head == 0u);    // its own cursor, untouched

    {
        Arcane::Text::TextCommands cmds(second.buffer, second.selections, DefaultEditContext(second));
        cmds.MoveDocumentEnd(false);
        cmds.InsertText("\nthree");
    }
    CHECK(first.buffer.Text().ToString() == "one!\ntwo\nthree");
    CHECK(first.selections.Primary().head == 4u);
    first.SyncDisplay();                               // the version moved: the row count follows
    CHECK(first.display.DisplayRowCount() == 3u);
}

TEST_CASE("text layout: gutter width, gutter numbers and the visible row window", "[text-view]")
{
    CHECK(GutterWidth(10, 8.0f, TextLineNumbers::Absolute) == 40.0f);      // 3 digits minimum + 2 padding
    CHECK(GutterWidth(123456, 8.0f, TextLineNumbers::Relative) == 64.0f);  // 6 digits + 2
    CHECK(GutterWidth(10, 8.0f, TextLineNumbers::Off) == 8.0f);
    CHECK(GutterNumber(4, 9, TextLineNumbers::Absolute) == 5u);
    CHECK(GutterNumber(4, 9, TextLineNumbers::Relative) == 5u);
    CHECK(GutterNumber(9, 9, TextLineNumbers::Relative) == 0u);
    CHECK(GutterNumber(9, 9, TextLineNumbers::Hybrid) == 10u);
    CHECK(GutterNumber(12, 9, TextLineNumbers::Hybrid) == 3u);
    CHECK_FALSE(GutterNumber(4, 9, TextLineNumbers::Off).has_value());
    const DisplayRowRange r = VisibleDisplayRows(45.0f, 100.0f, 20.0f, 1000);
    CHECK(r.first == 2u);
    CHECK(r.last == 9u);                         // rows 2..7 visible, one row of margin
    CHECK(VisibleDisplayRows(0.0f, 100.0f, 20.0f, 3).last == 3u);
    CHECK(VisibleDisplayRows(0.0f, 100.0f, 0.0f, 3).last == 0u);
}
