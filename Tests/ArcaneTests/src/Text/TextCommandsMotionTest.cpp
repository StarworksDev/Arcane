// Motions (text-editor spec s3.4, s3.6, s5.1): graphemes, words, goal column,
// tabs, folds, smart home, document edges, and the undo-group boundary.

#include "TextCase.hpp"

#include <Arcane/Text/Core/DisplayMap.hpp>

using namespace Arcane::Text;
using namespace Arcane::Text::Test;

TEST_CASE("Motions: left/right by grapheme, collapsing a selection without extend", "[text-commands]")
{
    const std::string family = S({ 0x1F468, 0x200D, 0x1F469 });
    CheckCases({ { "a|bc", "ab|c" }, { "^ab|c", "ab|c" }, { "a|b|c", "ab|c|" }, { "abc|", "abc|" }, { "|" + family + "x", family + "|x" } },
               [](TextCommands& c) { c.MoveRight(false); });
    CheckCases({ { "ab|c", "a|bc" }, { "^ab|c", "|abc" }, { "|abc", "|abc" }, { "a|b|c", "|a|bc" } },
               [](TextCommands& c) { c.MoveLeft(false); });
    CheckCases({ { "ab|c", "a|b~c" } }, [](TextCommands& c) { c.MoveLeft(true); });
    CheckCases({ { "a|bc", "a^b|c" } }, [](TextCommands& c) { c.MoveRight(true); });
}

TEST_CASE("Motions: word right / left over words, punctuation, spaces and line breaks", "[text-commands]")
{
    CheckCases({ { "|foo.bar  baz\nqux", "foo|.bar  baz\nqux" }, { "foo|.bar", "foo.|bar" }, { "foo.bar|  baz", "foo.bar  baz|" },
                 { "baz|\nqux", "baz\n|qux" }, { "a|  \nb", "a  |\nb" }, { "caf" + S({ 0xE9 }) + "|", "caf" + S({ 0xE9 }) + "|" } },
               [](TextCommands& c) { c.MoveWordRight(false); });
    CheckCases({ { "foo.bar  baz|", "foo.bar  |baz" }, { "foo.bar  |baz", "foo.|bar  baz" }, { "a\n|b", "a|\nb" },
                 { "caf" + S({ 0xE9 }) + "|", "|caf" + S({ 0xE9 }) } },
               [](TextCommands& c) { c.MoveWordLeft(false); });
    CheckCases({ { "foo bar|", "foo |" }, { "foo |", "|" } }, [](TextCommands& c) { c.DeleteWordBack(); });
    CheckCases({ { "|foo bar", "| bar" } }, [](TextCommands& c) { c.DeleteWordForward(); });
    CHECK(WordChars::FromSpec("a-c_").IsWord(U'b'));
    CHECK_FALSE(WordChars::FromSpec("a-c_").IsWord(U'd'));
    CHECK(WordChars{}.IsWord(0x65E5));        // non-ASCII letters are word characters
    CHECK_FALSE(WordChars{}.IsWord(0x2014));  // an em dash is not
}

TEST_CASE("Motions: up/down keep the goal column through short rows and stop at the document edges", "[text-commands]")
{
    Doc d("abcdef|\nab\nabcdef");
    d.Cmd().MoveDown(false);
    CHECK(d.Show() == "abcdef\nab|\nabcdef");
    d.Cmd().MoveDown(false);
    CHECK(d.Show() == "abcdef\nab\nabcdef|");
    CheckCases({ { "ab|c\nd", "|abc\nd" } }, [](TextCommands& c) { c.MoveUp(false); });
    CheckCases({ { "abc\nd|e", "abc\nde|" } }, [](TextCommands& c) { c.MoveDown(false); });
    CheckCases({ { "\tx|\nabcdef", "\tx\nabcde|f" } }, [](TextCommands& c) { c.MoveDown(false); });   // tab = 4 columns
    CheckCases({ { "a|bc\ndef", "a^bc\nd|ef" } }, [](TextCommands& c) { c.MoveDown(true); });
    CheckCases({ { "a|\nb\nc\nd\ne", "a\nb\nc|\nd\ne" } }, [](TextCommands& c) { c.MovePageDown(2, false); });
    CheckCases({ { "a|\nb", "a\nb|" } }, [](TextCommands& c) { c.MovePageDown(10, false); });   // clamped to the last row
}

TEST_CASE("Motions: up/down step over folded rows through the display map", "[text-commands]")
{
    DisplayMap map;
    const std::vector<FoldRange> folds{ { 0, 2 } };   // rows 1 and 2 hidden
    map.SetFolds(folds, 4);
    EditContext ctx;
    ctx.display = &map;
    CheckCases({ { "|a\nb\nc\nd", "a\nb\nc\n|d" } }, [](TextCommands& c) { c.MoveDown(false); }, ctx);
    CheckCases({ { "a\nb\nc\n|d", "|a\nb\nc\nd" } }, [](TextCommands& c) { c.MoveUp(false); }, ctx);
}

TEST_CASE("Motions: smart home, line end, document edges, select all", "[text-commands]")
{
    CheckCases({ { "    fo|o", "    |foo" }, { "    |foo", "|    foo" }, { "|    foo", "    |foo" } },
               [](TextCommands& c) { c.MoveLineStart(false); });
    CheckCases({ { "fo|o\nbar", "foo|\nbar" } }, [](TextCommands& c) { c.MoveLineEnd(false); });
    CheckCases({ { "a\nb|c", "|a\nbc" } }, [](TextCommands& c) { c.MoveDocumentStart(false); });
    CheckCases({ { "a|\nbc", "a^\nbc|" } }, [](TextCommands& c) { c.MoveDocumentEnd(true); });
    CheckCases({ { "a|b\nc", "^ab\nc|" } }, [](TextCommands& c) { c.SelectAll(); });
}

TEST_CASE("Motions: a cursor move ends the typing undo group", "[text-commands]")
{
    Doc d("|");
    d.Cmd().InsertText("a");
    d.Cmd().MoveLeft(false);
    d.Cmd().MoveRight(false);
    d.Cmd().InsertText("b");
    REQUIRE(d.Cmd().Undo());
    CHECK(d.Show() == "a|");
}

TEST_CASE("Motions: word motions and word deletes never split a grapheme cluster", "[text-commands]")
{
    const std::string family = S({ 0x1F468, 0x200D, 0x1F469 });
    const std::string heart = S({ 0x2764, 0xFE0F });
    const std::string accented = "." + S({ 0x0301 });
    CheckCases({ { "|" + family + "x", family + "|x" }, { "|" + heart + "x", heart + "|x" }, { "|" + accented + "x", accented + "|x" },
                 { "|#" + S({ 0xFE0F, 0x20E3 }) + "x", "#" + S({ 0xFE0F, 0x20E3 }) + "|x" } },
               [](TextCommands& c) { c.MoveWordRight(false); });
    CheckCases({ { "x" + family + "|", "x|" + family }, { "x" + heart + "|", "x|" + heart }, { "x" + accented + "|", "x|" + accented } },
               [](TextCommands& c) { c.MoveWordLeft(false); });
    CheckCases({ { "x" + family + "|", "x|" }, { "x" + heart + "|", "x|" }, { "x" + accented + "|", "x|" } },
               [](TextCommands& c) { c.DeleteWordBack(); });
}

TEST_CASE("Motions: a DisplayMap that lags the rope never yields a row past the end", "[text-commands]")
{
    DisplayMap map;
    map.SetFolds({}, 10);   // claims 10 rows; the rope has 3
    EditContext ctx;
    ctx.display = &map;
    CheckCases({ { "a|\nb\nc", "a\nb\nc|" } }, [](TextCommands& c) { c.MovePageDown(8, false); }, ctx);
}
