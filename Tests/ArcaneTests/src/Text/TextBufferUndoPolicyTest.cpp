// Undo grouping and the memory cap (text-editor spec s3.3), driven by an
// injected clock so the 300 ms window is deterministic.

#include <catch2/catch_test_macros.hpp>

#include <Arcane/Text/Core/TextBuffer.hpp>

#include <string>
#include <string_view>
#include <vector>

using namespace Arcane::Text;

namespace
{
    struct Typist
    {
        TextBuffer buf{ Rope::FromUtf8(""), EolMap{} };
        SelectionSet sels = SelectionSet::Cursor(0);
        std::uint64_t now = 1000;

        Typist() { buf.SetClock([this] { return now; }); }

        void Type(std::string_view t, TransactionKind kind)
        {
            const ByteOffset at = sels.Primary().head;
            const SelectionSet after = SelectionSet::Cursor(at + t.size());
            buf.BeginTransaction(sels, kind);
            buf.Edit(std::vector<EditOp>{ { { at, at }, std::string(t) } });
            buf.EndTransaction(after);
            sels = after;
        }
    };
}

TEST_CASE("Undo grouping: typing within the window is one step; any boundary starts a new one", "[text-buffer]")
{
    Typist t;
    t.Type("a", TransactionKind::Typing);
    t.now += 100;
    t.Type("b", TransactionKind::Typing);
    t.now += 100;
    t.Type("c", TransactionKind::Typing);
    CHECK(t.buf.UndoDepth() == 1u);
    t.now += 301;
    t.Type("d", TransactionKind::Typing);   // the window passed
    CHECK(t.buf.UndoDepth() == 2u);
    t.now += 10;
    t.Type("e", TransactionKind::Other);    // Other never merges
    CHECK(t.buf.UndoDepth() == 3u);
    t.now += 10;
    t.Type("f", TransactionKind::Typing);   // nor does anything merge into an Other entry
    CHECK(t.buf.UndoDepth() == 4u);
    t.now += 10;
    t.buf.BreakUndoGroup();
    t.Type("g", TransactionKind::Typing);
    CHECK(t.buf.UndoDepth() == 5u);
    t.now += 10;
    t.Type("h", TransactionKind::Deleting); // a different kind
    CHECK(t.buf.UndoDepth() == 6u);
    t.now += 10;
    t.sels = SelectionSet::Cursor(0);       // the cursor moved between keystrokes
    t.Type("i", TransactionKind::Deleting);
    CHECK(t.buf.UndoDepth() == 7u);
    CHECK(t.buf.Text().ToString() == "iabcdefgh");
    SelectionSet s = t.sels;
    for (int k = 0; k < 6; ++k) t.buf.Undo(s);
    CHECK(t.buf.Text().ToString() == "abc");
    t.buf.Undo(s);
    CHECK(t.buf.Text().ToString().empty());   // "abc" was one step
}

TEST_CASE("Undo grouping: a save seals the group, and groupMs 0 disables merging", "[text-buffer]")
{
    Typist t;
    t.Type("a", TransactionKind::Typing);
    t.buf.MarkSaved();
    t.now += 10;
    t.Type("b", TransactionKind::Typing);
    CHECK(t.buf.UndoDepth() == 2u);
    SelectionSet s = t.sels;
    t.buf.Undo(s);
    CHECK_FALSE(t.buf.Dirty());

    Typist u;
    u.buf.SetUndoPolicy({ 0, std::uint64_t(1) << 26 });
    u.Type("a", TransactionKind::Typing);
    u.now += 1;
    u.Type("b", TransactionKind::Typing);
    CHECK(u.buf.UndoDepth() == 2u);
}

TEST_CASE("Undo memory cap: the oldest entries drop first, and a step bigger than the cap leaves no history", "[text-buffer]")
{
    Typist t;
    t.buf.SetUndoPolicy({ 300, 4096 });
    std::vector<std::string> states{ "" };
    for (int i = 0; i < 10; ++i)
    {
        t.now += 1000;
        t.Type(std::string(1000, static_cast<char>('a' + i)), TransactionKind::Other);
        states.push_back(t.buf.Text().ToString());
    }
    CHECK(t.buf.UndoBytes() <= 4096u);
    CHECK(t.buf.DroppedUndoEntries() > 0u);
    CHECK(t.buf.UndoDepth() + t.buf.DroppedUndoEntries() == 10u);
    SelectionSet s = t.sels;
    while (t.buf.Undo(s)) {}
    CHECK(t.buf.Text().ToString() == states[t.buf.DroppedUndoEntries()]);

    Typist big;
    big.buf.SetUndoPolicy({ 300, 100 });
    big.Type(std::string(1000, 'z'), TransactionKind::Other);
    CHECK(big.buf.UndoDepth() == 0u);
    CHECK(big.buf.DroppedUndoEntries() == 1u);
    CHECK(big.buf.Text().Size() == 1000u);
    CHECK(big.buf.Dirty());
}

TEST_CASE("Undo grouping: undo and redo seal the entry they leave on top", "[text-buffer]")
{
    Typist t;
    t.Type("a", TransactionKind::Typing);
    t.now += 10;
    {
        // Backspace: a Deleting step removing the "a".
        const SelectionSet after = SelectionSet::Cursor(0);
        t.buf.BeginTransaction(t.sels, TransactionKind::Deleting);
        t.buf.Edit(std::vector<EditOp>{ { { 0, 1 }, "" } });
        t.buf.EndTransaction(after);
        t.sels = after;
    }
    REQUIRE(t.buf.UndoDepth() == 2u);
    t.now += 10;
    SelectionSet s = t.sels;
    REQUIRE(t.buf.Undo(s));                   // "a" is back, the cursor after it
    t.sels = s;
    REQUIRE(t.buf.Text().ToString() == "a");
    t.now += 10;
    t.Type("b", TransactionKind::Typing);     // inside the window, the cursor did not move
    CHECK(t.buf.Text().ToString() == "ab");
    CHECK(t.buf.UndoDepth() == 2u);           // "a" and "b" are separate steps
    s = t.sels;
    REQUIRE(t.buf.Undo(s));
    CHECK(t.buf.Text().ToString() == "a");    // only "b" is undone

    Typist r;
    r.Type("x", TransactionKind::Typing);
    SelectionSet rs = r.sels;
    REQUIRE(r.buf.Undo(rs));
    REQUIRE(r.buf.Redo(rs));
    r.sels = rs;
    r.now += 10;
    r.Type("y", TransactionKind::Typing);
    CHECK(r.buf.UndoDepth() == 2u);           // a redo is a boundary as well
}

TEST_CASE("Undo memory cap: a lowered cap trims a redo-heavy history from the far end", "[text-buffer]")
{
    Typist t;
    std::vector<std::string> states{ "" };
    for (int i = 0; i < 6; ++i)
    {
        t.now += 1000;
        t.Type(std::string(1000, static_cast<char>('a' + i)), TransactionKind::Other);
        states.push_back(t.buf.Text().ToString());
    }
    SelectionSet s = t.sels;
    while (t.buf.Undo(s)) {}                  // all six steps are on the redo stack
    REQUIRE(t.buf.RedoDepth() == 6u);
    REQUIRE(t.buf.Text().ToString().empty());
    t.buf.SetUndoPolicy({ 300, 4096 });       // about three 1000-byte steps fit
    CHECK(t.buf.UndoBytes() <= 4096u);
    CHECK(t.buf.RedoDepth() < 6u);
    CHECK(t.buf.RedoDepth() > 0u);
    CHECK(t.buf.DroppedUndoEntries() == 6u - t.buf.RedoDepth());
    const std::size_t kept = t.buf.RedoDepth();
    while (t.buf.Redo(s)) {}                  // the NEAR redos survive, in order
    CHECK(t.buf.Text().ToString() == states[kept]);
}
