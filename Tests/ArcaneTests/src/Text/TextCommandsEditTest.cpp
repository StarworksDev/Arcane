// TextCommands editing (text-editor spec s2.1, s5.1, s11.1): one and several
// cursors, selections replaced, graphemes deleted whole, one undo step.

#include "TextCase.hpp"

using namespace Arcane::Text;
using namespace Arcane::Text::Test;

TEST_CASE("TextCommands harness: markers round-trip", "[text-commands]")
{
    for (const char* s : { "|", "a|b", "^ab|c", "a|bc~d", "|x|y|", "^ab| ^cd|" })
    {
        const Marked m = ParseMarked(s);
        CHECK(FormatMarked(m.text, SelectionSet(m.sels).All()) == s);
    }
}

TEST_CASE("TextCommands: InsertText replaces every selection and leaves each cursor after its text", "[text-commands]")
{
    CheckCases({ { "a|c", "ab|c" }, { "|x|y|", "b|xb|yb|" }, { "^abc| d^ef|", "b| db|" }, { "a|bc~d", "ab|d" } },
               [](TextCommands& c) { c.InsertText("b"); });
    CheckCases({ { "|", "one\ntwo\nthree|" } }, [](TextCommands& c) { c.InsertText("one\r\ntwo\rthree"); });
}

TEST_CASE("TextCommands: Backspace and Delete remove whole grapheme clusters", "[text-commands]")
{
    const std::string acute = "e" + S({ 0x301 });
    const std::string family = S({ 0x1F468, 0x200D, 0x1F469, 0x200D, 0x1F467 });
    CheckCases({ { "ab|c", "a|c" }, { "|abc", "|abc" }, { "a|b|c", "|c" }, { acute + "|x", "|x" }, { "^abc|", "|" },
                 { "a\n|b", "a|b" }, { family + "|", "|" } },
               [](TextCommands& c) { c.Backspace(); });
    CheckCases({ { "a|bc", "a|c" }, { "abc|", "abc|" }, { "|a\nb", "|\nb" }, { "a|\nb", "a|b" }, { "|" + family + "x", "|x" },
                 { "^ab|c", "|c" } },
               [](TextCommands& c) { c.DeleteForward(); });
}

TEST_CASE("TextCommands: paste distributes one text per selection when the counts match", "[text-commands]")
{
    CheckCases({ { "|a\n|b\n|c", "1|a\n2|b\n3|c" } },
               [](TextCommands& c) { c.InsertPerSelection(std::vector<std::string>{ "1", "2", "3" }); });
    CheckCases({ { "|a\n|b", "x\ny\nz|a\nx\ny\nz|b" } },
               [](TextCommands& c) { c.InsertPerSelection(std::vector<std::string>{ "x", "y", "z" }); });
    CheckCases({ { "^ab|c", "X\nY|c" } }, [](TextCommands& c) { c.Paste("X\r\nY"); });
    CheckCases({ { "^ab|c ^de|", "|c |" } }, [](TextCommands& c) { c.DeleteSelections(); });
}

TEST_CASE("TextCommands: copy takes the selected text, or the whole line for a cursor", "[text-commands]")
{
    Doc d("ab|c\n^de|f");
    CHECK(d.Cmd().CopySelections() == std::vector<std::string>{ "abc\n", "de" });
}

TEST_CASE("TextCommands: consecutive typing is one undo step that restores the cursors", "[text-commands]")
{
    Doc d("a|");
    d.Cmd().InsertText("b");
    d.Cmd().InsertText("c");
    CHECK(d.Show() == "abc|");
    REQUIRE(d.Cmd().Undo());
    CHECK(d.Show() == "a|");
    REQUIRE(d.Cmd().Redo());
    CHECK(d.Show() == "abc|");
    d.Cmd().Backspace();   // a different kind: its own step
    REQUIRE(d.Cmd().Undo());
    CHECK(d.Show() == "abc|");
}

TEST_CASE("TextCommands: Typing then Deleting is a group boundary; consecutive Deleting merges", "[text-commands]")
{
    {
        Doc d("a|");
        d.Cmd().InsertText("b");
        d.Cmd().Backspace();
        CHECK(d.Show() == "a|");
        REQUIRE(d.Cmd().Undo());
        CHECK(d.Show() == "ab|");
    }
    {
        Doc d("abc|");
        d.Cmd().Backspace();
        d.Cmd().Backspace();
        CHECK(d.Show() == "a|");
        CHECK(d.Buffer().UndoDepth() == 1u);
        REQUIRE(d.Cmd().Undo());
        CHECK(d.Show() == "abc|");
    }
}

TEST_CASE("TextCommands: EditEach keeps a selection in place when its op would overlap an earlier one", "[text-commands]")
{
    Doc d("|ab|cd");
    d.Cmd().EditEach(TransactionKind::Other, [](const Selection&) -> std::optional<TextCommands::SelectionEdit> {
        return TextCommands::SelectionEdit{ { { 0, 3 }, "X" }, 1, 1 };
    });
    CHECK(d.Show() == "X|d");
}

namespace
{
    // A selection as callers hand it in: id 0 means "allocate one".
    Selection CallerSel(ByteOffset anchor, ByteOffset head, std::uint32_t id = 0)
    {
        return Selection{ id, anchor, head, std::nullopt };
    }
}

TEST_CASE("TextCommands: SetSelections assigns ids, picks the primary, merges, and never edits", "[text-commands]")
{
    // id-0 selections get fresh, distinct ids; the one-argument form makes the last one primary.
    {
        Doc d("abcd|");
        const auto version = d.Buffer().Version();
        d.Cmd().SetSelections({ CallerSel(0, 1), CallerSel(2, 2) });
        CHECK(d.Show() == "^a|b|cd");
        REQUIRE(d.Sels().Size() == 2u);
        CHECK(d.Sels().All()[0].id != 0u);
        CHECK(d.Sels().All()[1].id != 0u);
        CHECK(d.Sels().All()[0].id != d.Sels().All()[1].id);
        CHECK(d.Sels().Primary().head == 2u);
        CHECK(d.Buffer().Version() == version);
        CHECK(d.Buffer().UndoDepth() == 0u);
    }
    // primaryIndex becomes Primary(), even over a caller-supplied higher id.
    {
        Doc d("abcd|");
        d.Cmd().SetSelections({ CallerSel(1, 1), CallerSel(3, 3) }, 0);
        CHECK(d.Sels().Primary().head == 1u);
        d.Cmd().SetSelections({ CallerSel(1, 1, 7), CallerSel(3, 3, 9) }, 0);
        CHECK(d.Sels().Primary().head == 1u);
        d.Cmd().SetSelections({ CallerSel(1, 1), CallerSel(3, 3) }, 99);   // out of range: the last one
        CHECK(d.Sels().Primary().head == 3u);
    }
    // Overlapping selections merge (the SelectionSet rule); the merged one stays primary.
    {
        Doc d("abcd|");
        d.Cmd().SetSelections({ CallerSel(0, 2), CallerSel(1, 3) }, 1);
        CHECK(d.Show() == "^abc|d");
        CHECK(d.Sels().Size() == 1u);
    }
    // Offsets past the end are clamped; an empty list is ignored.
    {
        Doc d("ab|");
        d.Cmd().SetSelections({ CallerSel(9, 9) });
        CHECK(d.Show() == "ab|");
        d.Cmd().SetSelections({ CallerSel(0, 0) });
        d.Cmd().SetSelections({});
        CHECK(d.Show() == "|ab");
    }
}

TEST_CASE("TextCommands: ApplyEdits is one transaction with caller-computed selections", "[text-commands]")
{
    // Empty ops: the selections change, nothing is recorded.
    {
        Doc d("ab|c");
        const auto depth = d.Buffer().UndoDepth();
        const auto version = d.Buffer().Version();
        d.Cmd().ApplyEdits(TransactionKind::Other, {}, { CallerSel(0, 0) }, 0);
        CHECK(d.Show() == "|abc");
        CHECK(d.Buffer().UndoDepth() == depth);
        CHECK(d.Buffer().Version() == version);
        CHECK_FALSE(d.Buffer().Dirty());
    }
    // One call = one undo step; `after` is in post-edit offsets; undo restores the pre-edit selections.
    {
        Doc d("a|bc|d");
        d.Cmd().ApplyEdits(TransactionKind::Other, { { { 1, 1 }, "X" }, { { 3, 3 }, "Y" } }, { CallerSel(0, 0), CallerSel(5, 5) }, 1);
        CHECK(d.Show() == "|aXbcY|d");
        CHECK(d.Sels().Primary().head == 5u);
        CHECK(d.Buffer().UndoDepth() == 1u);
        REQUIRE(d.Cmd().Undo());
        CHECK(d.Show() == "a|bc|d");
        REQUIRE(d.Cmd().Redo());
        CHECK(d.Show() == "|aXbcY|d");
    }
    // Empty `after`: the current selections map through the edit.
    {
        Doc d("ab|c");
        d.Cmd().ApplyEdits(TransactionKind::Other, { { { 0, 0 }, ">" } }, {}, 0);
        CHECK(d.Show() == ">ab|c");
    }
}

TEST_CASE("TextCommands: ApplyEdits groups by kind like every other command", "[text-commands]")
{
    // Other never merges into a typing group.
    {
        Doc d("a|");
        d.Cmd().InsertText("b");
        d.Cmd().ApplyEdits(TransactionKind::Other, { { { 2, 2 }, "c" } }, { CallerSel(3, 3) }, 0);
        CHECK(d.Show() == "abc|");
        CHECK(d.Buffer().UndoDepth() == 2u);
        REQUIRE(d.Cmd().Undo());
        CHECK(d.Show() == "ab|");
    }
    // Typing continues a typing group when the cursor did not move in between (vim insert sessions).
    {
        Doc d("a|");
        d.Cmd().InsertText("b");
        d.Cmd().ApplyEdits(TransactionKind::Typing, { { { 2, 2 }, "c" } }, { CallerSel(3, 3) }, 0);
        CHECK(d.Show() == "abc|");
        CHECK(d.Buffer().UndoDepth() == 1u);
        REQUIRE(d.Cmd().Undo());
        CHECK(d.Show() == "a|");
    }
}
