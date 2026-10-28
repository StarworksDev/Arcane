// Comment toggles (text-editor spec s7, s6.3): grammar tokens as parameters,
// minimum indentation, blank rows untouched, Neovim gc padding.

#include "TextCase.hpp"

using namespace Arcane::Text;
using namespace Arcane::Text::Test;

namespace
{
    EditContext Tokens(std::string line, std::string begin, std::string end)
    {
        EditContext c;
        c.comment = { std::move(line), std::move(begin), std::move(end) };
        return c;
    }
}

TEST_CASE("ToggleLineComment: comment at the smallest indentation, uncomment when all rows are", "[text-commands]")
{
    const EditContext c = Tokens("//", "/*", "*/");
    CheckCases({ { "a|b\n  cd", "// a|b\n  cd" },
                 { "^  a\n    b\n\n  c|", "^  // a\n  //   b\n\n  // c|" },
                 { "  // a|\n  //b", "  a|\n  //b" },
                 { "^// a\nb|", "^// // a\n// b|" },
                 { "^  //a\n  // b|", "^  a\n  b|" } },
               [](TextCommands& cmd) { cmd.ToggleLineComment(); }, c);
    CheckCases({ { "x|", "# x|" } }, [](TextCommands& cmd) { cmd.ToggleLineComment(); }, Tokens("#", "", ""));
    Doc none("x|", Tokens("", "", ""));
    CHECK_FALSE(none.Cmd().ToggleLineComment());
    CHECK(none.Show() == "x|");
}

TEST_CASE("ToggleBlockComment: wrap, unwrap (with inner spaces), empty selection", "[text-commands]")
{
    const EditContext c = Tokens("//", "/*", "*/");
    CheckCases({ { "a^bc|d", "a^/* bc */|d" }, { "a^/* bc */|d", "a^bc|d" }, { "a|b", "a/*|*/b" }, { "a|bc~d", "a|/* bc */~d" } },
               [](TextCommands& cmd) { cmd.ToggleBlockComment(); }, c);
    CheckCases({ { "x|", "// x|" } }, [](TextCommands& cmd) { cmd.ToggleBlockComment(); }, Tokens("//", "", ""));
}

TEST_CASE("ToggleBlockComment: wrap then unwrap restores the text", "[text-commands]")
{
    const EditContext c = Tokens("//", "/*", "*/");
    for (const char* body : { " x ", "a = 1; " })
    {
        const std::string before = std::string("^") + body + "|";
        Doc d(before, c);
        REQUIRE(d.Cmd().ToggleBlockComment());
        CHECK(d.Show() == std::string("^/* ") + body + " */|");
        REQUIRE(d.Cmd().ToggleBlockComment());
        CHECK(d.Show() == before);
    }
}
