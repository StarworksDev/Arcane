// Line operations (text-editor spec s7): one and several cursors.

#include "TextCase.hpp"

using namespace Arcane::Text;
using namespace Arcane::Text::Test;

TEST_CASE("SelectLine: whole rows, extended by a row on each repeat", "[text-commands]")
{
    Doc d("a|b\ncd\nef");
    d.Cmd().SelectLine();
    CHECK(d.Show() == "^ab\n|cd\nef");
    d.Cmd().SelectLine();
    CHECK(d.Show() == "^ab\ncd\n|ef");
    d.Cmd().SelectLine();
    CHECK(d.Show() == "^ab\ncd\nef|");
    d.Cmd().SelectLine();
    CHECK(d.Show() == "^ab\ncd\nef|");
}

TEST_CASE("DuplicateLines: rows for cursors, text for selections", "[text-commands]")
{
    CheckCases({ { "a|b\ncd", "ab\na|b\ncd" }, { "ab\ncd|", "ab\ncd\ncd|" }, { "^ab|c", "^ab|abc" }, { "a|b|c", "abc\na|b|c" } },
               [](TextCommands& c) { c.DuplicateLines(); });
    // A selection and a cursor on one row: the cursor's row copy (offset 0) comes
    // AFTER the selection's copy (offset 2) in selection order, and must not be
    // dropped. The row is copied above; the selection keeps the original "ab"
    // (now on the lower row) and its copy follows it.
    CheckCases({ { "^ab|c|", "abc\n^ab|abc|" } }, [](TextCommands& c) { c.DuplicateLines(); });
    // A selection ending where a cursor's row starts: both copies go in at offset 3,
    // the selection's first, then the row's.
    CheckCases({ { "^ab\n|c|d", "^ab\n|ab\ncd\nc|d" } }, [](TextCommands& c) { c.DuplicateLines(); });
}

TEST_CASE("DeleteLines: covered rows go, the cursor keeps its column on the next row", "[text-commands]")
{
    CheckCases({ { "ab\nc|d\nef", "ab\ne|f" }, { "ab\ncd|", "ab|" }, { "|ab", "|" }, { "a|b\nc|d\nef", "e|f" },
                 { "^ab\n|cd", "|cd" } },   // the selection ends at row 1's start: only row 0 goes
               [](TextCommands& c) { c.DeleteLines(); });
}

TEST_CASE("MoveLinesUp/Down: blocks swap with their neighbour row and carry their selections", "[text-commands]")
{
    CheckCases({ { "ab\nc|d\nef", "c|d\nab\nef" }, { "a|b\ncd", "a|b\ncd" } }, [](TextCommands& c) { c.MoveLinesUp(); });
    CheckCases({ { "ab\nc|d\nef", "ab\nef\nc|d" }, { "a|\nb\nc|\nd", "b\na|\nd\nc|" }, { "ab\nc|d", "ab\nc|d" } },
               [](TextCommands& c) { c.MoveLinesDown(); });
    Doc edge("a|b\ncd");
    CHECK_FALSE(edge.Cmd().MoveLinesUp());
    REQUIRE(edge.Cmd().MoveLinesDown());
    REQUIRE(edge.Cmd().Undo());
    CHECK(edge.Show() == "a|b\ncd");
}

TEST_CASE("JoinLines: the break and the next indentation become one space", "[text-commands]")
{
    CheckCases({ { "foo|\n   bar", "foo| bar" }, { "a|\n\nb", "a|\nb" }, { "^a\nb\nc|", "^a b c|" }, { "last|", "last|" },
                 { "a|\nb\nc|\nd", "a| b\nc| d" },
                 { "foo|  \n  bar", "foo|  bar" },    // the row ends in spaces: none added
                 { "foo|\n  bar", "foo| bar" },       // exactly one space
                 { "foo|\t\nbar", "foo|\tbar" },      // the row ends in a tab: none added
                 { "foo|\n   \nbar", "foo|\nbar" } }, // a blank next row: none added
               [](TextCommands& c) { c.JoinLines(); });
}

#ifdef NDEBUG
TEST_CASE("MoveLines, DeleteLines, DuplicateLines: a refused Edit returns false and keeps the selections", "[text-commands]")
{
    // The outer edit runs the observer, which re-enters the commands: its Edit is refused in Release.
    struct Reenter final : EditObserver
    {
        Doc* doc = nullptr;
        std::function<bool(TextCommands&)> command;
        bool result = true;
        bool kept = false;
        void OnBufferEdited(std::span<const EditShift>, std::uint64_t) override
        {
            const std::string before = doc->Show();
            result = command(doc->Cmd());
            kept = doc->Show() == before;
        }
    };
    const std::pair<const char*, std::function<bool(TextCommands&)>> commands[] = {
        { "MoveLinesDown", [](TextCommands& c) { return c.MoveLinesDown(); } },
        { "DeleteLines", [](TextCommands& c) { return c.DeleteLines(); } },
        { "DuplicateLines", [](TextCommands& c) { return c.DuplicateLines(); } },
    };
    for (const auto& [name, command] : commands)
    {
        INFO(name);
        Doc d("a|b\ncd\nef");
        Reenter r;
        r.doc = &d;
        r.command = command;
        d.Buffer().AddObserver(r);
        d.Cmd().InsertText("x");
        d.Buffer().RemoveObserver(r);
        CHECK_FALSE(r.result);
        CHECK(r.kept);
    }
}
#endif
