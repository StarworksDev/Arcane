// TE4-10 (spec s5.2, s3.2): the find bar's model -- type-to-search from where
// the bar opened, "3 of 17", next/previous, Replace / Replace All (one undo),
// Alt+Enter behind maxCursors, in-selection, errors; results computed on an
// older version are carried forward through the edit log (D-R4).
#include <catch2/catch_test_macros.hpp>
#include <Arcane/Text/Core/TextCommands.hpp>
#include "TextEditor/View/FindBarModel.hpp"
#include <chrono>
#include <string>

using namespace Arcane;
using namespace Arcane::Text;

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
    std::string Needles(int n)
    {
        std::string s;
        for (int i = 0; i < n; ++i) s += "line " + std::to_string(i) + " needle\n";
        return s;
    }
    Editor::FindBarFrame Frame(SelectionSet& sels, std::uint32_t maxCursors = 10000)
    {
        Editor::FindBarFrame f;
        f.selections = &sels;
        f.wordChars = "A-Za-z0-9_";
        f.limits = Lim();
        f.firstVisibleRow = 0;
        f.lastVisibleRow = 1000;
        f.scrollbarBuckets = 10;
        f.maxCursors = maxCursors;
        return f;
    }
    void Settle(Editor::FindBarModel& m, const Editor::FindBarFrame& f)
    {
        for (int i = 0; i < 6; ++i)
        {
            m.Update(f);
            REQUIRE(m.Worker().WaitIdle(std::chrono::seconds(5)));
        }
        m.Update(f);
    }
    bool Selected(const SelectionSet& s, ByteRange r)
    {
        const Selection& p = s.Primary();
        return std::min(p.anchor, p.head) == r.begin && std::max(p.anchor, p.head) == r.end;
    }
}

TEST_CASE("Find bar model: typing searches from where the bar opened; '3 of 17'; next and previous", "[text-findbar]")
{
    TextBuffer buf(Rope::FromUtf8(Needles(17)), EolMap());
    SelectionSet sels;
    sels.SetSingle(buf.Text().LineStart(2), buf.Text().LineStart(2));
    Editor::FindBarModel m(buf);
    m.Open(false, sels);
    m.SetQueryText("needle");
    const auto f = Frame(sels);
    Settle(m, f);
    REQUIRE(m.ActiveMatch().has_value());
    CHECK(m.ActiveMatch()->begin == buf.Text().LineStart(2) + 7);
    CHECK(Selected(sels, *m.ActiveMatch()));
    CHECK(m.CountText() == "3 of 17");
    CHECK(m.VisibleMatches().size() == 17);
    CHECK(m.Buckets().size() == 10);
    m.Next();
    Settle(m, f);
    CHECK(m.CountText() == "4 of 17");
    m.Previous();
    Settle(m, f);
    CHECK(m.CountText() == "3 of 17");
}

TEST_CASE("Find bar model: an edit drops the active match on its row; the count is kept, then brought up to date", "[text-findbar]")
{
    TextBuffer buf(Rope::FromUtf8(Needles(17)), EolMap());
    SelectionSet sels;
    Editor::FindBarModel m(buf);
    m.Open(false, sels);
    m.SetQueryText("needle");
    const auto f = Frame(sels);
    Settle(m, f);
    REQUIRE(m.ActiveMatch().has_value());
    sels.SetSingle(0, 0);
    TextCommands(buf, sels).InsertText("needle ");
    CHECK_FALSE(m.ActiveMatch().has_value());                    // its row was edited: matches are never anchors (spec s3.2)
    m.Update(f);
    CHECK_FALSE(m.ActiveMatch().has_value());                    // carried forward: dropped, not moved onto other text
    CHECK(m.CountText() == "17 results");                        // D-R4: the last count is kept, never "..." again
    Settle(m, f);
    CHECK(m.CountText() == "18 results");
    REQUIRE(m.VisibleMatches().size() == 18);
    CHECK(m.VisibleMatches()[0].begin == 0);
}

TEST_CASE("Find bar model: a log that grows every poll keeps a count that updates and settles, never '...' (D-R4)", "[text-findbar]")
{
    TextBuffer buf(Rope::FromUtf8(Needles(2000)), EolMap());
    SelectionSet sels;
    Editor::FindBarModel m(buf);
    m.Open(false, sels);
    m.SetQueryText("needle");
    const auto f = Frame(sels);
    Settle(m, f);
    REQUIRE(m.CountText() == "1 of 2000");
    for (int i = 0; i < 40; ++i)
    {
        buf.AppendExternal("line " + std::to_string(2000 + i) + " needle\n");   // Follow (TE1): one batch, no undo entry
        m.Update(f);                                             // the result in hand is one append behind
        const std::string text = m.CountText();
        INFO(text);
        REQUIRE(text.rfind("1 of ", 0) == 0);                    // never "...", the active match kept its index
        CHECK(std::stoull(text.substr(5)) == static_cast<unsigned long long>(2000 + i));   // and the total moves on
        REQUIRE(m.Worker().WaitIdle(std::chrono::seconds(5)));   // the top-up (only the tail) finishes
    }
    Settle(m, f);
    CHECK(m.CountText() == "1 of 2040");                         // the log stopped: the count settles, exact

    m.Next();
    m.Update(f);                                                 // the Find is submitted ...
    REQUIRE(m.Worker().WaitIdle(std::chrono::seconds(5)));
    buf.AppendExternal("line 9999 needle\n");                    // ... and the log grows before it is read
    m.Update(f);                                                 // carried forward and applied, not asked again
    REQUIRE(m.ActiveMatch().has_value());
    CHECK(m.ActiveMatch()->begin == buf.Text().LineStart(1) + 7);
    CHECK(Selected(sels, *m.ActiveMatch()));
}

TEST_CASE("Find bar model: Replace All is one undo step; Replace uses capture groups on the active match only", "[text-findbar]")
{
    TextBuffer buf(Rope::FromUtf8(Needles(17)), EolMap());
    SelectionSet sels;
    Editor::FindBarModel m(buf);
    m.Open(true, sels);
    m.SetQueryText("needle");
    m.SetReplaceText("pin");
    const auto f = Frame(sels);
    Settle(m, f);
    m.ReplaceAll();
    Settle(m, f);
    CHECK(buf.Text().ToString().find("needle") == std::string::npos);
    CHECK(buf.Undo(sels));
    CHECK(buf.Text().ToString() == Needles(17));

    TextBuffer kv(Rope::FromUtf8("k1=v1\nk2=v2"), EolMap());
    SelectionSet kvSels;
    Editor::FindBarModel r(kv);
    r.Open(true, kvSels);
    r.SetRegex(true);
    r.SetQueryText("(k\\d)=(v\\d)");
    r.SetReplaceText("$2=$1");
    const auto kf = Frame(kvSels);
    Settle(r, kf);
    REQUIRE(r.ActiveMatch().has_value());
    CHECK(r.ActiveMatch()->begin == 0);
    r.Replace();
    Settle(r, kf);
    CHECK(kv.Text().ToString() == "v1=k1\nk2=v2");
    REQUIRE(r.ActiveMatch().has_value());
    CHECK(r.ActiveMatch()->begin == 6);                          // Replace moved on to the next match
}

TEST_CASE("Find bar model: Replace on an empty match moves past it instead of replacing at one place forever", "[text-findbar]")
{
    // rev-2 4.6: the next search started where the replacement ended and found the same empty match again.
    TextBuffer buf(Rope::FromUtf8("ab"), EolMap());
    SelectionSet sels;
    sels.SetSingle(0, 0);
    Editor::FindBarModel m(buf);
    m.Open(true, sels);
    m.SetRegex(true);
    m.SetQueryText("x*");
    m.SetReplaceText("-");
    const auto f = Frame(sels);
    Settle(m, f);
    REQUIRE(m.ActiveMatch().has_value());
    CHECK(m.ActiveMatch()->begin == 0);
    for (int i = 0; i < 3; ++i)
    {
        m.Replace();
        Settle(m, f);
    }
    CHECK(buf.Text().ToString() == "-a-b-");                     // Perl's s/x*/-/g, one press per match
}

TEST_CASE("Find bar model: Alt+Enter turns every match into a cursor, asking first above maxCursors", "[text-findbar]")
{
    TextBuffer buf(Rope::FromUtf8(Needles(17)), EolMap());
    SelectionSet sels;
    Editor::FindBarModel m(buf);
    m.Open(false, sels);
    m.SetQueryText("needle");
    const auto small = Frame(sels, 3);
    Settle(m, small);
    m.SelectAllAsCursors();
    Settle(m, small);
    CHECK(m.PendingCursorConfirmation());
    CHECK(m.PendingCursorCount() == 17);
    CHECK(sels.Size() == 1);
    m.ConfirmCursors(false);
    m.Update(small);
    CHECK_FALSE(m.PendingCursorConfirmation());
    CHECK(sels.Size() == 1);
    m.SelectAllAsCursors();
    Settle(m, small);
    m.ConfirmCursors(true);
    m.Update(small);
    CHECK(sels.Size() == 17);
    sels.SetSingle(0, 0);
    m.SelectAllAsCursors();
    Settle(m, Frame(sels));                                      // under the limit: no question
    CHECK_FALSE(m.PendingCursorConfirmation());
    CHECK(sels.Size() == 17);
}

TEST_CASE("Find bar model: a multi-line selection scopes the search to it", "[text-findbar]")
{
    TextBuffer buf(Rope::FromUtf8(Needles(17)), EolMap());
    SelectionSet sels;
    sels.SetSingle(buf.Text().LineStart(2), buf.Text().LineStart(5));
    Editor::FindBarModel m(buf);
    m.Open(false, sels);
    CHECK(m.InSelection());
    m.SetQueryText("needle");
    const auto f = Frame(sels);
    Settle(m, f);
    CHECK(m.CountText() == "1 of 3");
    CHECK(m.VisibleMatches().size() == 3);
}

TEST_CASE("Find bar model: a bad regex shows the engine's error; a multi-line query above the limit names the setting", "[text-findbar]")
{
    TextBuffer buf(Rope::FromUtf8(Needles(17)), EolMap());
    SelectionSet sels;
    Editor::FindBarModel m(buf);
    m.Open(false, sels);
    m.SetRegex(true);
    m.SetQueryText("(");
    auto f = Frame(sels);
    m.Update(f);
    CHECK_FALSE(m.ErrorText().empty());
    CHECK(m.CountText().empty());
    m.SetQueryText("needle\\nline");
    f.limits.multilineMaxBytes = 16;
    Settle(m, f);
    CHECK(m.ErrorText().find("editor.text.multilineSearchMaxMB") != std::string::npos);
}

TEST_CASE("Find bar model: changing the query drops a find still in flight for the old one", "[text-findbar]")
{
    // rev-2 4.4: Recompile did not cancel it, so a stale result moved the selection while the error showed.
    TextBuffer buf(Rope::FromUtf8(Needles(17)), EolMap());
    SelectionSet sels;
    Editor::FindBarModel m(buf);
    m.Open(false, sels);
    m.SetQueryText("needle");
    const auto f = Frame(sels);
    Settle(m, f);
    REQUIRE(m.ActiveMatch().has_value());
    const Selection before = sels.Primary();
    m.Next();
    m.Update(f);                                                 // the Find for "needle" is submitted ...
    REQUIRE(m.Worker().WaitIdle(std::chrono::seconds(5)));       // ... and done, its result queued
    m.SetRegex(true);
    m.SetQueryText("(");                                         // ... when the query turns invalid
    m.Update(f);
    CHECK_FALSE(m.ErrorText().empty());
    CHECK(sels.Primary().anchor == before.anchor);               // the old query's result never landed
    CHECK(sels.Primary().head == before.head);
}

TEST_CASE("Find bar model: a multi-line query's kept count is marked approximate after an edit", "[text-findbar]")
{
    TextBuffer buf(Rope::FromUtf8(Needles(5)), EolMap());
    SelectionSet sels;
    Editor::FindBarModel m(buf);
    m.Open(false, sels);
    m.SetRegex(true);
    m.SetQueryText("needle\\nline");
    const auto f = Frame(sels);
    Settle(m, f);
    CHECK(m.CountText().find("4") != std::string::npos);        // rows 0..3 continue onto a "line ..." row
    buf.AppendExternal("line 5 needle\n");
    m.Update(f);
    CHECK(m.CountText().find("~4") != std::string::npos);        // kept, but a spanning match may have changed
    Settle(m, f);
    CHECK(m.CountText().find("~") == std::string::npos);
    CHECK(m.CountText().find("5") != std::string::npos);
}

TEST_CASE("Find bar model: a read-only document refuses Replace and Replace All; find still works", "[text-findbar]")
{
    TextBuffer buf(Rope::FromUtf8(Needles(17)), EolMap());
    SelectionSet sels;
    Editor::FindBarModel m(buf);
    m.Open(true, sels);
    m.SetQueryText("needle");
    m.SetReplaceText("pin");
    m.SetReadOnly(true);
    CHECK_FALSE(m.ReplaceMode());   // the replace row closes
    m.SetReplaceMode(true);
    CHECK_FALSE(m.ReplaceMode());   // and cannot be reopened
    const auto f = Frame(sels);
    Settle(m, f);
    const std::string before = buf.Text().ToString();
    m.ReplaceAll();
    Settle(m, f);
    m.Replace();
    Settle(m, f);
    m.Replace();
    Settle(m, f);
    CHECK(buf.Text().ToString() == before);
    m.Next();
    Settle(m, f);
    CHECK(m.ActiveMatch().has_value());   // find keeps working

    m.SetReadOnly(false);                 // Enable editing: Replace All works again
    m.SetReplaceMode(true);
    CHECK(m.ReplaceMode());
    m.ReplaceAll();
    Settle(m, f);
    CHECK(buf.Text().ToString().find("needle") == std::string::npos);
}
