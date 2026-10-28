// Multi-cursor commands (text-editor spec s3.2, s7): Sublime's Ctrl+D,
// Alt+F3, Ctrl+Shift+L, Ctrl+Alt+Up/Down, and the maxCursors confirmation.

#include "TextCase.hpp"

using namespace Arcane::Text;
using namespace Arcane::Text::Test;

TEST_CASE("AddNextMatch: the word first, then each next occurrence, wrapping, skipping selected ones", "[text-commands]")
{
    Doc d("foo bar fo|o baz foo");
    REQUIRE(d.Cmd().AddNextMatch());
    CHECK(d.Show() == "foo bar ^foo| baz foo");
    REQUIRE(d.Cmd().AddNextMatch());
    CHECK(d.Show() == "foo bar ^foo| baz ^foo|");
    REQUIRE(d.Cmd().AddNextMatch());
    CHECK(d.Show() == "^foo| bar ^foo| baz ^foo|");
    CHECK(d.Sels().Primary().Range() == ByteRange{ 0, 3 });
    CHECK_FALSE(d.Cmd().AddNextMatch());
    CheckCases({ { "a^o b|o b", "a^o b|^o b|" } }, [](TextCommands& c) { c.AddNextMatch(); });   // plain substring, not a word
}

TEST_CASE("SelectAllMatches, SplitSelectionIntoLines, SingleSelection", "[text-commands]")
{
    CheckCases({ { "a.b a.b|", "a.^b| a.^b|" }, { "^ab| x ab", "^ab| x ^ab|" } }, [](TextCommands& c) { c.SelectAllMatches(); });
    CheckCases({ { "^ab\ncd\nef|", "^ab|\n^cd|\n^ef|" }, { "^ab\ncd\n|ef", "^ab|\n^cd|\nef" }, { "a|b", "a|b" } },
               [](TextCommands& c) { c.SplitSelectionIntoLines(); });
    CheckCases({ { "a|b|c", "ab|c" } }, [](TextCommands& c) { c.SingleSelection(); });
}

TEST_CASE("AddCursorBelow/Above keep the column and stop at the edges", "[text-commands]")
{
    Doc d("ab|c\nabcd\nx");
    REQUIRE(d.Cmd().AddCursorBelow());
    CHECK(d.Show() == "ab|c\nab|cd\nx");
    REQUIRE(d.Cmd().AddCursorBelow());
    CHECK(d.Show() == "ab|c\nab|cd\nx|");
    CHECK_FALSE(d.Cmd().AddCursorBelow());
    Doc top("a|b\ncd");
    CHECK_FALSE(top.Cmd().AddCursorAbove());
    Doc up("ab\nc|d");
    REQUIRE(up.Cmd().AddCursorAbove());
    CHECK(up.Show() == "a|b\nc|d");
}

TEST_CASE("maxCursors: above the limit the hook decides; without a hook the command refuses", "[text-commands]")
{
    std::size_t asked = 0;
    EditContext refuse;
    refuse.maxCursors = 2;
    refuse.confirmCursors = [&](std::size_t n) {
        asked = n;
        return false;
    };
    Doc no("|a a a a", refuse);
    CHECK_FALSE(no.Cmd().SelectAllMatches());
    CHECK(asked == 4u);
    CHECK(no.Show() == "|a a a a");

    EditContext accept = refuse;
    accept.confirmCursors = [](std::size_t) { return true; };
    Doc yes("|a a a a", accept);
    REQUIRE(yes.Cmd().SelectAllMatches());
    CHECK(yes.Show() == "^a| ^a| ^a| ^a|");

    EditContext silent;
    silent.maxCursors = 2;
    Doc none("^ab\ncd\nef|", silent);
    CHECK_FALSE(none.Cmd().SplitSelectionIntoLines());
    CHECK(none.Show() == "^ab\ncd\nef|");
}

TEST_CASE("FindForward/FindAll find matches that straddle rope chunks", "[text-commands]")
{
    std::string text;
    for (int i = 0; i < 50; ++i) text += "xyz-needle-";
    const Rope r = Rope::FromUtf8(text, 8);
    CHECK(TextCommands::FindForward(r, "needle", 0) == ByteOffset(4));
    CHECK(TextCommands::FindForward(r, "needle", 5) == ByteOffset(15));
    CHECK_FALSE(TextCommands::FindForward(r, "absent", 0).has_value());
    CHECK(TextCommands::FindAll(r, "needle").size() == 50u);
    CHECK(TextCommands::FindAll(Rope::FromUtf8("aaaa"), "aa") == std::vector<ByteOffset>{ 0, 2 });   // non-overlapping
}

TEST_CASE("AddNextMatch from an empty cursor matches whole words; a user selection matches substrings", "[text-commands]")
{
    Doc word("i| if i int i");
    REQUIRE(word.Cmd().AddNextMatch());
    CHECK(word.Show() == "^i| if i int i");
    REQUIRE(word.Cmd().AddNextMatch());
    CHECK(word.Show() == "^i| if ^i| int i");
    REQUIRE(word.Cmd().AddNextMatch());
    CHECK(word.Show() == "^i| if ^i| int ^i|");
    CHECK_FALSE(word.Cmd().AddNextMatch());

    Doc user("^i| if i int i");
    REQUIRE(user.Cmd().AddNextMatch());
    CHECK(user.Show() == "^i| ^i|f i int i");

    // Word mode ends when the selection set is changed by anything else.
    Doc broken("i| if i int i");
    REQUIRE(broken.Cmd().AddNextMatch());
    broken.Sels().SetSingle(0, 1);   // the user re-makes the same selection
    REQUIRE(broken.Cmd().AddNextMatch());
    CHECK(broken.Show() == "^i| ^i|f i int i");
}

TEST_CASE("SelectAllMatches from an empty cursor matches whole words; a user selection matches substrings", "[text-commands]")
{
    CheckCases({ { "i| if i int i", "^i| if ^i| int ^i|" }, { "^i| if i int i", "^i| ^i|f ^i| ^i|nt ^i|" } },
               [](TextCommands& c) { c.SelectAllMatches(); });
}

TEST_CASE("Matches never land inside a grapheme cluster", "[text-commands]")
{
    const std::string acute = S({ 0x301 });
    Doc d("x e" + acute + " ^e|");
    CHECK_FALSE(d.Cmd().AddNextMatch());
    Doc all("x e" + acute + " ^e|");
    REQUIRE(all.Cmd().SelectAllMatches());
    CHECK(all.Sels().Size() == 1u);
}

TEST_CASE("SelectAllMatches keeps the primary's own range even when it overlaps an earlier hit", "[text-commands]")
{
    Doc d("a^aa|");
    REQUIRE(d.Cmd().SelectAllMatches());
    CHECK(d.Show() == "a^aa|");
    CHECK(d.Sels().Primary().Range() == ByteRange{ 1, 3 });
}
