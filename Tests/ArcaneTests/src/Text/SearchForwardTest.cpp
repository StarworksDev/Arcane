// TE4-10 (D-R4, spec s3.2): search results carried to a newer version through TE1's edit
// log with TE3-16's MapRowForward -- a range moves with edits elsewhere and is dropped when
// an edit touched its row; EditedRowSpan agrees with MapRowForward.
#include <catch2/catch_test_macros.hpp>
#include <rapidcheck.h>
#include <rapidcheck/catch.h>
#include <Arcane/Text/Core/SearchForward.hpp>
#include <Arcane/Text/Core/TextCommands.hpp>
#include <Arcane/Text/Syntax/HighlightCache.hpp>   // MapRowForward
#include <algorithm>
#include <optional>
#include <span>
#include <string>

using namespace Arcane::Text;

TEST_CASE("Search forward: a range moves with an edit elsewhere and is dropped by an edit on its row", "[text-search]")
{
    TextBuffer buf(Rope::FromUtf8("aa\nbb needle\ncc\n"), EolMap());
    const RopeSnapshot before = buf.Snapshot();
    const ByteRange needle{ 6, 12 };                             // row 1
    SelectionSet sels;
    sels.SetSingle(0, 0);
    TextCommands(buf, sels).InsertText("top\n");                 // a row inserted above it
    std::optional<std::span<const EditLogEntry>> edits = EditsSinceCovered(buf, before.version);
    REQUIRE(edits.has_value());
    const std::optional<ByteRange> moved = MapRangeForward(needle, before.rope, *edits, buf.Text());
    REQUIRE(moved.has_value());
    CHECK(buf.Text().Substr(*moved) == "needle");
    const RopeSnapshot mid = buf.Snapshot();
    sels.SetSingle(buf.Text().LineStart(2), buf.Text().LineStart(2));
    TextCommands(buf, sels).InsertText("x");                     // typed on the needle's row
    edits = EditsSinceCovered(buf, mid.version);
    REQUIRE(edits.has_value());
    CHECK_FALSE(MapRangeForward(*moved, mid.rope, *edits, buf.Text()).has_value());
    REQUIRE(EditsSinceCovered(buf, buf.Version()).has_value());
    CHECK(EditsSinceCovered(buf, buf.Version())->empty());       // nothing since now: nothing to map
}

TEST_CASE("Search forward: a multi-line range survives only when every row it spans does", "[text-search]")
{
    TextBuffer buf(Rope::FromUtf8("a\nb\nc\nd\n"), EolMap());
    const RopeSnapshot before = buf.Snapshot();
    const ByteRange span{ 2, 6 };                                // "b\nc\n": rows 1..3 (it ends at row 3's start)
    SelectionSet sels;
    sels.SetSingle(4, 4);
    TextCommands(buf, sels).InsertText("C");                     // row 2, inside the span
    const auto edits = EditsSinceCovered(buf, before.version);
    REQUIRE(edits.has_value());
    CHECK_FALSE(MapRangeForward(span, before.rope, *edits, buf.Text()).has_value());
}

TEST_CASE("Search forward: a log that no longer reaches back is a gap", "[text-search]")
{
    TextBuffer buf(Rope::FromUtf8("x"), EolMap());
    const std::uint64_t old = buf.Version();
    SelectionSet sels;
    sels.SetSingle(0, 0);
    for (int i = 0; i < 8300; ++i)                               // TE1 trims to the newest 4096 batches once the log passes twice that
    {
        const EditOp op{ { 0, 0 }, "y" };
        buf.BeginTransaction(sels);
        buf.Edit(std::span<const EditOp>(&op, 1));
        buf.EndTransaction(sels);
    }
    CHECK_FALSE(EditsSinceCovered(buf, old).has_value());
}

TEST_CASE("Search forward: EditedRowSpan agrees with MapRowForward -- rows outside it are untouched and map one to one (property)", "[text-search]")
{
    rc::prop("random edit batches", [] {
        const int initialRows = *rc::gen::inRange(1, 30);
        std::string text;
        for (int i = 0; i < initialRows; ++i) text += "r" + std::to_string(i) + "\n";
        TextBuffer buf(Rope::FromUtf8(text), EolMap());
        const RopeSnapshot before = buf.Snapshot();
        SelectionSet sels;
        sels.SetSingle(0, 0);
        const int batches = *rc::gen::inRange(1, 6);
        for (int k = 0; k < batches; ++k)
        {
            const ByteOffset size = buf.Text().Size();
            const ByteOffset at = *rc::gen::inRange<ByteOffset>(0, size + 1);
            const ByteOffset len = *rc::gen::inRange<ByteOffset>(0, std::min<ByteOffset>(size - at, 8) + 1);
            const std::string insert = *rc::gen::element<std::string>("", "x", "\n", "y\nz\n");
            if (len == 0 && insert.empty()) continue;
            const EditOp op{ { at, at + len }, insert };
            buf.BeginTransaction(sels);
            buf.Edit(std::span<const EditOp>(&op, 1));
            buf.EndTransaction(sels);
        }
        const auto log = EditsSinceCovered(buf, before.version);
        RC_ASSERT(log.has_value());
        if (log->empty()) return;
        const std::uint32_t rowsBefore = before.rope.LineCount(), rowsAfter = buf.Text().LineCount();
        const std::optional<EditedRows> span = EditedRowSpan(*log, rowsBefore);
        RC_ASSERT(span.has_value());
        RC_ASSERT(span->first <= span->lastBefore);
        RC_ASSERT(span->first <= span->lastAfter);
        RC_ASSERT(rowsBefore - 1 - span->lastBefore == rowsAfter - 1 - span->lastAfter);
        const auto line = [](const Rope& r, std::uint32_t row) { return r.Substr({ r.LineStart(row), r.LineEnd(row) }); };
        for (std::uint32_t row = 0; row < rowsBefore; ++row)
        {
            if (row >= span->first && row <= span->lastBefore) continue;
            const std::uint32_t now = row < span->first ? row : row - span->lastBefore + span->lastAfter;
            RC_ASSERT(MapRowForward(row, *log) == std::optional<std::uint32_t>(now));   // TE3-16's mapping agrees
            RC_ASSERT(line(before.rope, row) == line(buf.Text(), now));              // and the row is untouched
        }
    });
}
