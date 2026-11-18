// TE4-7 (spec s2.1, s3.2, s5.2): replacement expansion, Replace All as ONE
// undo step through TextCommands, matches -> selections, the cursor gate.
#include <catch2/catch_test_macros.hpp>
#include <Arcane/Text/Core/SearchCommands.hpp>
#include <string>
#include <utility>
#include <vector>

using namespace Arcane::Text;
using Sels = std::vector<std::pair<ByteOffset, ByteOffset>>;

namespace
{
    SearchLimits Lim()
    {
        SearchLimits l;
        l.regex.matchLimit = 10000000;
        l.regex.depthLimit = 100000;
        l.multilineMaxBytes = 1u << 20;
        return l;
    }
    Sels Sel(const SelectionSet& s)
    {
        Sels out;
        for (const Selection& x : s.All()) out.emplace_back(x.anchor, x.head);
        return out;
    }
    std::vector<EditOp> ReplaceOps(const TextBuffer& buf, std::string pattern, std::string replacement, bool regex)
    {
        SearchQuery q;
        q.text = std::move(pattern);
        q.regex = regex;
        q.caseSensitive = true;
        const CompiledQuery cq = TextSearch::Compile(q, "");
        std::vector<EditOp> ops;
        TextSearch::ForEachMatch(buf.Snapshot(), cq, { 0, buf.Text().Size() + 1 }, Lim(), nullptr, [&](const SearchHit& h)
        {
            ops.push_back(EditOp{ h.range, ExpandReplacement(replacement, h, regex) });
            return true;
        }, nullptr);
        return ops;
    }
}

TEST_CASE("Search edits: replacement expansion -- groups, $$, escapes; plain mode is literal", "[text-search]")
{
    TextBuffer buf(Rope::FromUtf8("key=value"), EolMap());
    const auto ops = ReplaceOps(buf, "(\\w+)=(\\w+)", "$2:$1 ${1}$$ \\t\\n\\\\ $9", true);
    REQUIRE(ops.size() == 1);
    CHECK(ops[0].text == "value:key key$ \t\n\\ ");                  // $9 does not exist: empty
    const auto plain = ReplaceOps(buf, "key", "$1\\n", false);
    REQUIRE(plain.size() == 1);
    CHECK(plain[0].text == "$1\\n");
}

TEST_CASE("Search edits: $10 is group 10 whenever the pattern has ten groups, set or not", "[text-search]")
{
    // rev-2 4.5: the matched-slot count (10 here: group 10 did not take part) made $10 read "$1" + "0".
    TextBuffer buf(Rope::FromUtf8("abcdefghi"), EolMap());
    const auto ten = ReplaceOps(buf, "(a)(b)(c)(d)(e)(f)(g)(h)(i)(x)?", "[$10|$1]", true);
    REQUIRE(ten.size() == 1);
    CHECK(ten[0].text == "[|a]");
    const auto nine = ReplaceOps(buf, "(a)(b)(c)(d)(e)(f)(g)(h)(i)", "[$10]", true);
    REQUIRE(nine.size() == 1);
    CHECK(nine[0].text == "[a0]");                               // nine groups: $1, then a literal 0
}

TEST_CASE("Search edits: Replace All of an empty match and a longer one at the same offset is one valid batch", "[text-search]")
{
    // rev-2 4.6: pcre2demo's loop reports "" and "a" both at offset 0; the batch merges them.
    TextBuffer buf(Rope::FromUtf8("a"), EolMap());
    SelectionSet sels;
    sels.SetSingle(0, 0);
    auto ops = ReplaceOps(buf, "x*|a", "<$0>", true);
    REQUIRE(ops.size() == 3);
    SearchCommands::ReplaceAll(buf, sels, std::move(ops));
    CHECK(buf.Text().ToString() == "<><a><>");                   // Perl's s/x*|a/<$&>/g
    CHECK(buf.Undo(sels));
    CHECK(buf.Text().ToString() == "a");
}

TEST_CASE("Search edits: Replace All is one undo step and one redo step", "[text-search]")
{
    TextBuffer buf(Rope::FromUtf8("a1 b2 a3\na4"), EolMap());
    SelectionSet sels;
    sels.SetSingle(9, 9);
    auto ops = ReplaceOps(buf, "a(\\d)", "x$1", true);
    REQUIRE(ops.size() == 3);
    SearchCommands::ReplaceAll(buf, sels, std::move(ops));
    CHECK(buf.Text().ToString() == "x1 b2 x3\nx4");
    CHECK(sels.Size() == 1);
    CHECK(sels.Primary().head == 9);                             // a caret at a match's start stays at its start
    CHECK(buf.Undo(sels));
    CHECK(buf.Text().ToString() == "a1 b2 a3\na4");
    CHECK(buf.Redo(sels));
    CHECK(buf.Text().ToString() == "x1 b2 x3\nx4");
    CHECK(buf.Undo(sels));
    CHECK_FALSE(buf.Undo(sels));                                 // nothing else was recorded
}

TEST_CASE("Search edits: Replace One replaces the range and keeps the replacement selected", "[text-search]")
{
    TextBuffer buf(Rope::FromUtf8("foo bar foo"), EolMap());
    SelectionSet sels;
    sels.SetSingle(8, 11);
    CHECK(SearchCommands::ReplaceOne(buf, sels, { 8, 11 }, "baz!"));
    CHECK(buf.Text().ToString() == "foo bar baz!");
    CHECK(Sel(sels) == Sels{ { 8, 12 } });
    CHECK_FALSE(SearchCommands::ReplaceOne(buf, sels, { 40, 41 }, "x"));
}

TEST_CASE("Search edits: matches become selections; the one at or after the focus is primary", "[text-search]")
{
    TextBuffer buf(Rope::FromUtf8("0123456789ab"), EolMap());
    SelectionSet sels;
    TextCommands cmd(buf, sels);                                 // selections change through TextCommands only (spec s2.1)
    const std::vector<ByteRange> ranges = { { 0, 2 }, { 5, 7 }, { 10, 12 } };
    SearchCommands::SelectRanges(cmd, ranges, 4);
    CHECK(Sel(sels) == Sels{ { 0, 2 }, { 5, 7 }, { 10, 12 } });
    CHECK(sels.Primary().anchor == 5);
    SearchCommands::SelectRanges(cmd, ranges, 99);
    CHECK(sels.Primary().anchor == 10);                          // nothing after the focus: the last one
}

TEST_CASE("Search edits: placing selections is an undo-group boundary", "[text-search]")
{
    // rev-2 4.11: without the break, typing, a jump that lands where the caret was, and typing
    // again merged into one undo step.
    TextBuffer buf(Rope::FromUtf8("ab"), EolMap());
    SelectionSet sels;
    sels.SetSingle(0, 0);
    TextCommands cmd(buf, sels);
    cmd.InsertText("x");                                         // "xab", caret 1
    const std::vector<ByteRange> here = { { 1, 1 } };
    SearchCommands::SelectRanges(cmd, here, 0);                  // the caret where it already is
    cmd.InsertText("y");                                         // "xyab"
    CHECK(buf.Undo(sels));
    CHECK(buf.Text().ToString() == "xab");                       // "y" alone
}

TEST_CASE("Search edits: the maxCursors gate (spec s3.2)", "[text-search]")
{
    CHECK(CheckCursorCount(0, 10) == CursorGate::Empty);
    CHECK(CheckCursorCount(10, 10) == CursorGate::Proceed);
    CHECK(CheckCursorCount(11, 10) == CursorGate::NeedsConfirmation);
}
