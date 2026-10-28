// Indentation commands (text-editor spec s6.4, s8): tab size, spaces/tabs,
// auto-indent, one indent unit per covered row, soft-tab backspace.

#include "TextCase.hpp"

using namespace Arcane::Text;
using namespace Arcane::Text::Test;

namespace
{
    EditContext Ctx(std::uint32_t tab, bool spaces, bool autoIndent = true)
    {
        EditContext c;
        c.tabSize = tab;
        c.insertSpaces = spaces;
        c.autoIndent = autoIndent;
        return c;
    }
}

TEST_CASE("Newline: auto-indent copies the row's indentation up to the cursor", "[text-commands]")
{
    CheckCases({ { "    foo|", "    foo\n    |" }, { "  |  foo", "  \n  |  foo" }, { "\tx|y", "\tx\n\t|y" },
                 { "^ab|c", "\n|c" }, { "a|\n  b|", "a\n|\n  b\n  |" } },
               [](TextCommands& c) { c.Newline(); }, Ctx(4, true));
    CheckCases({ { "    foo|", "    foo\n|" } }, [](TextCommands& c) { c.Newline(); }, Ctx(4, true, false));
}

TEST_CASE("Tab: spaces to the next tab stop, a tab character, or indent for multi-row selections", "[text-commands]")
{
    CheckCases({ { "ab|", "ab  |" }, { "|x", "    |x" }, { "a\tb|", "a\tb   |" }, { "^a\nb|", "^    a\n    b|" } },
               [](TextCommands& c) { c.Tab(); }, Ctx(4, true));
    CheckCases({ { "ab|", "ab\t|" } }, [](TextCommands& c) { c.Tab(); }, Ctx(4, false));
}

TEST_CASE("Indent and Outdent: one unit per covered non-blank row", "[text-commands]")
{
    CheckCases({ { "a|b\nc", "    a|b\nc" }, { "^a\n\nb|", "^    a\n\n    b|" }, { "^a\n|b", "^    a\n|b" },
                 { "|a\n|b", "    |a\n    |b" } },
               [](TextCommands& c) { c.Indent(); }, Ctx(4, true));
    CheckCases({ { "a|", "\ta|" } }, [](TextCommands& c) { c.Indent(); }, Ctx(4, false));
    CheckCases({ { "    |a", "|a" }, { "      a|", "  a|" }, { "\t\ta|", "\ta|" }, { "  a|", "a|" }, { "^    a\n  b|", "^a\nb|" },
                 { "a|", "a|" } },
               [](TextCommands& c) { c.Outdent(); }, Ctx(4, true));
}

TEST_CASE("Backspace: inside space-only indentation it deletes back to the previous tab stop", "[text-commands]")
{
    CheckCases({ { "        |x", "    |x" }, { "   |x", "|x" }, { "    a  |", "    a |" }, { "     |", "    |" } },
               [](TextCommands& c) { c.Backspace(); }, Ctx(4, true));
    CheckCases({ { "        |x", "       |x" } }, [](TextCommands& c) { c.Backspace(); }, Ctx(4, false));
}
