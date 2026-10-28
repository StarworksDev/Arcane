// External changes and line-ending conversion (text-editor spec s3.5, s5.3).

#include <catch2/catch_test_macros.hpp>

#include <Arcane/Text/Core/TextBuffer.hpp>

#include <string>
#include <vector>

using namespace Arcane::Text;

namespace
{
    void Commit(TextBuffer& buf, const SelectionSet& sels, std::vector<EditOp> ops)
    {
        buf.BeginTransaction(sels);
        buf.Edit(ops);
        buf.EndTransaction(sels);
    }
}

TEST_CASE("AppendExternal: no undo entry, the document stays clean, version and log advance", "[text-buffer]")
{
    TextBuffer buf(Rope::FromUtf8("line1\n"), EolMap{});
    SelectionSet s = SelectionSet::Cursor(0);
    Commit(buf, s, { { { 0, 0 }, ">" } });
    buf.MarkSaved();
    const auto version = buf.Version();
    const auto changeId = buf.ChangeId();
    AnchorSet ends;
    const AnchorSet::Id tailAnchor = ends.Add({ buf.Text().Size(), Bias::Right });
    buf.RegisterAnchors(ends);
    buf.AppendExternal("line2\nline3\n");
    CHECK(buf.Text().ToString() == ">line1\nline2\nline3\n");
    CHECK_FALSE(buf.Dirty());
    CHECK(buf.ChangeId() == changeId);
    CHECK(buf.Version() == version + 1);
    CHECK(buf.UndoDepth() == 1u);
    CHECK(ends.Get(tailAnchor).offset == buf.Text().Size());   // Follow: a Right anchor at the end stays at the end
    const auto log = buf.EditsSince(version);
    REQUIRE(log.size() == 1u);
    CHECK(log[0].firstRow == 1u);
    CHECK(log[0].rowDelta == 2);
    buf.UnregisterAnchors(ends);
    SelectionSet u = s;
    REQUIRE(buf.Undo(u));   // the history behind the append is still valid
    CHECK(buf.Text().ToString() == "line1\nline2\nline3\n");
    CHECK(buf.Dirty());
}

TEST_CASE("AppendExternal: a decoded tail keeps its own line endings", "[text-buffer]")
{
    TextBuffer buf(Rope::FromUtf8("a\n"), EolMap(Eol::CRLF));
    EolMap tail(Eol::CRLF);
    tail.SetStyle(1, Eol::LF);   // "b\r\nc\n"
    buf.AppendExternal("b\nc\n", tail);
    CHECK(buf.Eols().StyleOf(0) == Eol::CRLF);
    CHECK(buf.Eols().StyleOf(1) == Eol::CRLF);
    CHECK(buf.Eols().StyleOf(2) == Eol::LF);
}

TEST_CASE("ReloadExternal: one undoable step holding only the changed middle", "[text-buffer]")
{
    std::string before(100000, 'x');
    before[50000] = 'A';
    TextBuffer buf(Rope::FromUtf8(before), EolMap{});
    const SelectionSet s = SelectionSet::Cursor(60000);
    std::string after = before;
    after[50000] = 'B';
    buf.ReloadExternal(after, s);
    buf.MarkSaved();   // the buffer equals the file now
    CHECK(buf.Text().ToString() == after);
    CHECK_FALSE(buf.Dirty());
    CHECK(buf.UndoDepth() == 1u);
    CHECK(buf.UndoBytes() < 4096u);
    CHECK_FALSE(buf.LastReloadClearedHistory());
    SelectionSet u = s;
    REQUIRE(buf.Undo(u));
    CHECK(buf.Text().ToString() == before);
    CHECK(buf.Dirty());
    CHECK(u == s);
}

TEST_CASE("ReloadExternal: undo restores the old line endings exactly", "[text-buffer]")
{
    EolMap mixed(Eol::LF);
    mixed.SetStyle(0, Eol::CRLF);
    TextBuffer buf(Rope::FromUtf8("a\nb\n"), mixed);
    SelectionSet s;
    buf.ReloadExternal("a\nb\nc\n", EolMap(Eol::LF), s);
    CHECK_FALSE(buf.Eols().IsMixed());
    REQUIRE(buf.Undo(s));
    CHECK(buf.Text().ToString() == "a\nb\n");
    CHECK(buf.Eols() == mixed);
}

TEST_CASE("ReloadExternal: old text larger than the undo cap clears the history instead", "[text-buffer]")
{
    TextBuffer buf(Rope::FromUtf8(std::string(5000, 'a')), EolMap{});
    buf.SetUndoPolicy({ 300, 1000 });
    SelectionSet s;
    Commit(buf, s, { { { 0, 1 }, "b" } });
    REQUIRE(buf.UndoDepth() == 1u);
    buf.ReloadExternal(std::string(5000, 'c'), s);
    CHECK(buf.LastReloadClearedHistory());
    CHECK(buf.UndoDepth() == 0u);
    CHECK_FALSE(buf.CanRedo());
    CHECK(buf.Text().ToString() == std::string(5000, 'c'));
}

TEST_CASE("ReloadExternal: an entry over the cap clears the history even when the old text alone fits", "[text-buffer]")
{
    TextBuffer buf(Rope::FromUtf8(std::string(400, 'a')), EolMap{});
    buf.SetUndoPolicy({ 300, 1000 });
    SelectionSet s;
    Commit(buf, s, { { { 0, 1 }, "b" } });
    REQUIRE(buf.UndoDepth() == 1u);
    buf.ReloadExternal(std::string(800, 'c'), s);   // old middle 400 B fits; old + new 1200 B does not
    CHECK(buf.LastReloadClearedHistory());          // the note shows: the history was cleared on purpose
    CHECK(buf.UndoDepth() == 0u);
    CHECK(buf.DroppedUndoEntries() == 0u);          // nothing was silently evicted by the cap
    CHECK_FALSE(buf.CanRedo());
    CHECK_FALSE(buf.Undo(s));
    CHECK(buf.Text().ToString() == std::string(800, 'c'));
}

TEST_CASE("ReloadExternal: the trimmed middle never splits a code point", "[text-buffer]")
{
    // old "x" U+00E9 (C3 A9) "a" "y" = 78 C3 A9 61 79; new "x" U+00EA (C3 AA) "b" "y" = 78 C3 AA 62 79.
    // The byte-wise common prefix is 78 C3; it snaps back to 1 so the changed
    // middle begins on a code point, and the suffix "y" is already a start.
    struct Spy : EditObserver
    {
        std::vector<EditShift> seen;
        void OnBufferEdited(std::span<const EditShift> e, std::uint64_t) override { seen.assign(e.begin(), e.end()); }
    } spy;
    TextBuffer buf(Rope::FromUtf8("x\xC3\xA9" "ay"), EolMap{});
    buf.AddObserver(spy);
    const SelectionSet s = SelectionSet::Cursor(3);   // between U+00E9 (C3 A9) and "a": inside the changed middle
    buf.ReloadExternal("x\xC3\xAA" "by", s);
    REQUIRE(spy.seen.size() == 1u);
    CHECK(spy.seen[0].begin == 1u);
    CHECK(spy.seen[0].end == 4u);
    CHECK(spy.seen[0].newLength == 3u);
    SelectionSet u = s;
    REQUIRE(buf.Undo(u));
    REQUIRE(buf.Redo(u));                              // u = the reload's mapped selections
    const ByteOffset head = u.Primary().head;
    CHECK((head == 1u || head == 4u));                 // a code-point start of "x" U+00EA (C3 AA) "b" "y", never 2
    buf.RemoveObserver(spy);

    // The suffix side: U+00E9 (C3 A9) -> U+0129 (C4 A9) share only the trail byte A9.
    TextBuffer tail(Rope::FromUtf8("q\xC3\xA9"), EolMap{});
    tail.AddObserver(spy);
    tail.ReloadExternal("q\xC4\xA9", SelectionSet::Cursor(3));
    REQUIRE(spy.seen.size() == 1u);
    CHECK(spy.seen[0].begin == 1u);
    CHECK(spy.seen[0].end == 3u);                      // not 2: the shared A9 is not a code point
    tail.RemoveObserver(spy);
}

TEST_CASE("Whole-map undo and redo keep the line endings of rows appended after the entry", "[text-buffer]")
{
    // A reload that adds a row, then a Follow append whose last break is LF in
    // a CRLF file. Undo and redo of the reload must not reset that LF.
    TextBuffer buf(Rope::FromUtf8("a\nb\n"), EolMap(Eol::CRLF));
    SelectionSet s;
    buf.ReloadExternal("a\nx\ny\n", EolMap(Eol::CRLF), s);   // breaks: 2 -> 3
    buf.MarkSaved();
    EolMap tail(Eol::CRLF);
    tail.SetStyle(1, Eol::LF);                                 // the file now ends "c\r\nd\n"
    buf.AppendExternal("c\nd\n", tail);
    REQUIRE(buf.Eols().StyleOf(3) == Eol::CRLF);
    REQUIRE(buf.Eols().StyleOf(4) == Eol::LF);

    REQUIRE(buf.Undo(s));
    CHECK(buf.Text().ToString() == "a\nb\nc\nd\n");
    CHECK(buf.Eols().StyleOf(0) == Eol::CRLF);
    CHECK(buf.Eols().StyleOf(1) == Eol::CRLF);
    CHECK(buf.Eols().StyleOf(2) == Eol::CRLF);                 // "c"
    CHECK(buf.Eols().StyleOf(3) == Eol::LF);                   // "d": the appended LF, shifted up one row
    REQUIRE(buf.Redo(s));
    CHECK(buf.Text().ToString() == "a\nx\ny\nc\nd\n");
    CHECK(buf.Eols().StyleOf(3) == Eol::CRLF);
    CHECK(buf.Eols().StyleOf(4) == Eol::LF);

    // Convert, append, undo: the appended row keeps the ending it had in the file.
    TextBuffer conv(Rope::FromUtf8("a\n"), EolMap(Eol::LF));
    SelectionSet c;
    REQUIRE(conv.ConvertLineEndings(Eol::CRLF, c));
    conv.AppendExternal("b\n", EolMap(Eol::LF));               // the writer still writes LF
    REQUIRE(conv.Eols().StyleOf(1) == Eol::LF);
    REQUIRE(conv.Undo(c));
    CHECK(conv.Eols().StyleOf(0) == Eol::LF);
    CHECK(conv.Eols().StyleOf(1) == Eol::LF);
    REQUIRE(conv.Redo(c));
    CHECK(conv.Eols().StyleOf(0) == Eol::CRLF);
    CHECK(conv.Eols().StyleOf(1) == Eol::LF);
}

TEST_CASE("ConvertLineEndings: one undo step, dirty, no text change", "[text-buffer]")
{
    EolMap mixed(Eol::LF);
    mixed.SetStyle(1, Eol::CRLF);
    mixed.SetStyle(2, Eol::CR);
    TextBuffer buf(Rope::FromUtf8("a\nb\nc\nd"), mixed);
    SelectionSet s;
    const auto version = buf.Version();
    REQUIRE(buf.ConvertLineEndings(Eol::CRLF, s));
    CHECK(buf.Eols() == EolMap(Eol::CRLF));
    CHECK(buf.Dirty());
    CHECK(buf.Version() == version);
    CHECK(buf.UndoDepth() == 1u);
    CHECK_FALSE(buf.ConvertLineEndings(Eol::CRLF, s));   // already uniform
    REQUIRE(buf.Undo(s));
    CHECK(buf.Eols() == mixed);
    CHECK_FALSE(buf.Dirty());
    REQUIRE(buf.Redo(s));
    CHECK(buf.Eols() == EolMap(Eol::CRLF));
}

TEST_CASE("ClearHistory: drops undo and redo, keeps the text, ids and version", "[text-buffer]")
{
    TextBuffer buf(Rope::FromUtf8("abc"));
    SelectionSet s;
    Commit(buf, s, { { { 0, 0 }, "1" } });
    buf.MarkSaved();
    Commit(buf, s, { { { 0, 0 }, "2" } });
    Commit(buf, s, { { { 0, 0 }, "3" } });
    REQUIRE(buf.Undo(s));                    // one entry on each side
    REQUIRE(buf.CanUndo());
    REQUIRE(buf.CanRedo());
    const std::string text = buf.Text().ToString();
    const auto version = buf.Version();
    const auto changeId = buf.ChangeId();
    const bool dirty = buf.Dirty();
    REQUIRE(dirty);

    buf.ClearHistory();
    CHECK_FALSE(buf.CanUndo());
    CHECK_FALSE(buf.CanRedo());
    CHECK(buf.UndoDepth() == 0u);
    CHECK(buf.RedoDepth() == 0u);
    CHECK(buf.UndoBytes() == 0u);
    CHECK(buf.Text().ToString() == text);
    CHECK(buf.Version() == version);
    CHECK(buf.ChangeId() == changeId);
    CHECK(buf.Dirty() == dirty);              // savedChangeId untouched: still dirty
    CHECK_FALSE(buf.Undo(s));

    buf.MarkSaved();                          // the Reopen with Encoding sequence ends here
    CHECK_FALSE(buf.Dirty());
    Commit(buf, s, { { { 0, 0 }, "4" } });    // a new history starts from the cleared state
    CHECK(buf.UndoDepth() == 1u);
    REQUIRE(buf.Undo(s));
    CHECK(buf.Text().ToString() == text);
    CHECK_FALSE(buf.Dirty());
    CHECK_FALSE(buf.CanUndo());
}

TEST_CASE("ClearHistory: after a reload, undo cannot return to the old decoding", "[text-buffer]")
{
    TextBuffer buf(Rope::FromUtf8("caf"), EolMap(Eol::CRLF));
    SelectionSet s = SelectionSet::Cursor(3);
    buf.ReloadExternal("cafe\n", EolMap(Eol::LF), s);   // TE2-15: the same bytes decoded another way
    REQUIRE(buf.CanUndo());
    buf.ClearHistory();
    buf.MarkSaved();
    CHECK_FALSE(buf.CanUndo());
    CHECK_FALSE(buf.Dirty());
    CHECK(buf.Text().ToString() == "cafe\n");
    CHECK(buf.Eols() == EolMap(Eol::LF));
}

TEST_CASE("Undo byte accounting: ClearHistory zeroes it, a reload step keeps it equal to the entries", "[text-buffer]")
{
    TextBuffer buf(Rope::FromUtf8("abc\ndef\n"), EolMap{});
    SelectionSet s;
    Commit(buf, s, { { { 0, 0 }, "1" } });
    buf.BreakUndoGroup();
    Commit(buf, s, { { { 0, 0 }, "2" } });
    CHECK(buf.UndoBytes() == buf.RecomputeUndoBytes());
    const auto beforeReload = buf.UndoBytes();

    buf.ReloadExternal("21abc\nXYZ\nmore\n", EolMap(Eol::CRLF), s);   // one undo step
    REQUIRE_FALSE(buf.LastReloadClearedHistory());
    REQUIRE(buf.UndoDepth() == 3u);
    CHECK(buf.UndoBytes() > beforeReload);
    CHECK(buf.UndoBytes() == buf.RecomputeUndoBytes());

    REQUIRE(buf.Undo(s));                                   // moves onto the redo stack, bytes unchanged in total
    CHECK(buf.UndoBytes() == buf.RecomputeUndoBytes());
    REQUIRE(buf.Redo(s));
    CHECK(buf.UndoBytes() == buf.RecomputeUndoBytes());
    REQUIRE(buf.ConvertLineEndings(Eol::LF, s));
    CHECK(buf.UndoBytes() == buf.RecomputeUndoBytes());

    REQUIRE(buf.Undo(s));
    buf.ClearHistory();
    CHECK(buf.UndoBytes() == 0u);
    CHECK(buf.RecomputeUndoBytes() == 0u);
    Commit(buf, s, { { { 0, 0 }, "z" } });                   // no underflow, accounting restarts
    CHECK(buf.UndoBytes() == buf.RecomputeUndoBytes());
    REQUIRE(buf.Undo(s));
    CHECK(buf.UndoBytes() == buf.RecomputeUndoBytes());
}

TEST_CASE("Undo byte accounting: a reload that clears the history leaves zero bytes", "[text-buffer]")
{
    TextBuffer buf(Rope::FromUtf8(std::string(400, 'a')), EolMap{});
    buf.SetUndoPolicy({ 300, 1000 });
    SelectionSet s;
    Commit(buf, s, { { { 0, 1 }, "b" } });
    REQUIRE(buf.UndoBytes() > 0u);
    buf.ReloadExternal(std::string(800, 'c'), s);
    REQUIRE(buf.LastReloadClearedHistory());
    CHECK(buf.UndoBytes() == 0u);
    CHECK(buf.RecomputeUndoBytes() == 0u);
}

TEST_CASE("Merging typing steps charges only what the merge keeps", "[text-buffer]")
{
    constexpr int N = 40;
    std::uint64_t now = 0;
    const auto type = [&](TextBuffer& buf, bool merge) {
        buf.SetClock([&now] { return now; });
        for (int i = 0; i < N; ++i)
        {
            const SelectionSet at = SelectionSet::Cursor(static_cast<ByteOffset>(i));
            const SelectionSet next = SelectionSet::Cursor(static_cast<ByteOffset>(i + 1));
            buf.BeginTransaction(at, TransactionKind::Typing);
            buf.Edit(std::vector<EditOp>{ { { static_cast<ByteOffset>(i), static_cast<ByteOffset>(i) }, "k" } });
            buf.EndTransaction(next);
            now += 10;
            if (!merge) buf.BreakUndoGroup();
        }
    };
    TextBuffer merged;
    merged.SetUndoPolicy({ 300, std::uint64_t(64) * 1024 * 1024 });
    type(merged, true);
    TextBuffer separate;
    separate.SetUndoPolicy({ 300, std::uint64_t(64) * 1024 * 1024 });
    type(separate, false);
    REQUIRE(merged.UndoDepth() == 1u);
    REQUIRE(separate.UndoDepth() == static_cast<std::size_t>(N));
    CHECK(merged.UndoBytes() * 2 < separate.UndoBytes());
    CHECK(merged.UndoBytes() == merged.RecomputeUndoBytes());
    CHECK(separate.UndoBytes() == separate.RecomputeUndoBytes());

    // The same N batches in ONE transaction weigh exactly what the merged entry does.
    TextBuffer single;
    single.BeginTransaction(SelectionSet::Cursor(0), TransactionKind::Typing);
    for (int i = 0; i < N; ++i)
        single.Edit(std::vector<EditOp>{ { { static_cast<ByteOffset>(i), static_cast<ByteOffset>(i) }, "k" } });
    single.EndTransaction(SelectionSet::Cursor(N));
    CHECK(merged.UndoBytes() == single.UndoBytes());
}

#ifdef NDEBUG
TEST_CASE("External entry points refuse from an observer callback", "[text-buffer][guard]")
{
    struct Mutator final : EditObserver
    {
        TextBuffer* buf = nullptr;
        bool converted = true;
        void OnBufferEdited(std::span<const EditShift>, std::uint64_t) override
        {
            SelectionSet s;
            buf->AppendExternal("tail\n");
            buf->ReloadExternal("other", s);
            converted = buf->ConvertLineEndings(Eol::CRLF, s);
            buf->ClearHistory();
        }
    };
    TextBuffer buf(Rope::FromUtf8("abc\n"), EolMap{});
    Mutator m;
    m.buf = &buf;
    buf.AddObserver(m);
    SelectionSet s;
    Commit(buf, s, { { { 0, 0 }, "X" } });
    CHECK(buf.Text().ToString() == "Xabc\n");
    CHECK(buf.Version() == 1u);
    CHECK(buf.UndoDepth() == 1u);
    CHECK_FALSE(m.converted);
    CHECK(buf.CanUndo());
    buf.RemoveObserver(m);
}

TEST_CASE("External entry points refuse inside a transaction", "[text-buffer][guard]")
{
    TextBuffer buf(Rope::FromUtf8("abc\n"), EolMap{});
    SelectionSet s;
    Commit(buf, s, { { { 0, 0 }, "X" } });
    buf.BeginTransaction(s);
    const auto version = buf.Version();
    const auto depth = buf.UndoDepth();
    buf.AppendExternal("tail\n");
    CHECK(buf.Text().ToString() == "Xabc\n");
    CHECK(buf.Version() == version);
    buf.ReloadExternal("other", s);
    CHECK(buf.Text().ToString() == "Xabc\n");
    CHECK(buf.UndoDepth() == depth);
    CHECK_FALSE(buf.ConvertLineEndings(Eol::CRLF, s));
    buf.ClearHistory();
    buf.EndTransaction(s);
    CHECK(buf.UndoDepth() == depth);
    CHECK(buf.UndoBytes() == buf.RecomputeUndoBytes());
    CHECK(buf.UndoBytes() > 0u);
}
#endif
