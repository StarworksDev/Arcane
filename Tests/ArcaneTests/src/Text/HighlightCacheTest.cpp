#include <catch2/catch_test_macros.hpp>

#include "Helpers/TextGrammarFixtures.hpp"
#include "Helpers/TextHighlightFixtures.hpp"
#include <Arcane/Text/Core/Selection.hpp>
#include <Arcane/Text/Core/TextBuffer.hpp>
#include <Arcane/Text/Syntax/HighlightCache.hpp>

#include <string>
#include <vector>

using namespace Arcane::Text;
using namespace Arcane::Test;

namespace
{
    std::string Lines(std::uint32_t n, std::string_view line)
    {
        std::string s;
        for (std::uint32_t i = 0; i < n; ++i)
        {
            s += line;
            if (i + 1 < n) s += '\n';
        }
        return s;
    }

    SyntaxLimits Generous()
    {
        SyntaxLimits l;
        l.syncCatchUpLines = 1000000;   // no distance or per-frame line bound
        return l;                       // everything else 0 = unbounded
    }

    struct Env
    {
        ScopeTable scopes;
        GrammarSnapshot grammar = CompileTestGrammar(kBlockyGrammar, scopes);
        MatchScratch ui{ RegexLimits{} };
        HighlightCache::Services Services(std::function<std::uint64_t()> clock = {})
        {
            HighlightCache::Services s;
            s.uiScratch = &ui;
            s.clock = std::move(clock);
            return s;
        }
    };
}

TEST_CASE("HighlightCache: a near visible row is caught up synchronously and equals a full tokenize", "[text-highlight]")
{
    Env e;
    FakeHighlightText text(Lines(50, "if 12 \"s\" // c"));
    HighlightCache cache(text, e.grammar, e.Services(), Generous());
    cache.BeginFrame(0, 20);
    REQUIRE(cache.Line(10) != nullptr);
    CHECK(cache.Stats().syncLinesThisFrame == 11u);
    CHECK(cache.Frontier() == 11u);
    REQUIRE(cache.Line(5) != nullptr);
    CHECK(ReadyRowsMatchFull(cache, text, *e.grammar, 0));
}

TEST_CASE("HighlightCache: a row farther than syncCatchUpLines draws plain and costs the UI nothing", "[text-highlight]")
{
    Env e;
    FakeHighlightText text(Lines(1000, "x 1"));
    SyntaxLimits l;
    l.syncCatchUpLines = 100;
    HighlightCache cache(text, e.grammar, e.Services(), l);
    cache.BeginFrame(500, 540);
    CHECK(cache.Line(500) == nullptr);
    CHECK(cache.Stats().syncLinesThisFrame == 0u);
    REQUIRE(cache.Line(50) != nullptr);   // within 100 of the frontier (0)
    CHECK(cache.Stats().syncLinesThisFrame == 51u);
}

TEST_CASE("HighlightCache: the per-frame line bound holds across several Line() calls", "[text-highlight]")
{
    Env e;
    FakeHighlightText text(Lines(400, "x 1"));
    SyntaxLimits l;
    l.syncCatchUpLines = 100;
    HighlightCache cache(text, e.grammar, e.Services(), l);
    cache.BeginFrame(0, 200);
    REQUIRE(cache.Line(99) != nullptr);      // 100 lines: the whole frame's allowance
    CHECK(cache.Line(150) == nullptr);       // within distance, but the frame is spent
    CHECK(cache.Stats().syncLinesThisFrame == 100u);
    cache.BeginFrame(0, 200);
    CHECK(cache.Line(150) != nullptr);       // next frame
}

TEST_CASE("HighlightCache: the per-frame time bound holds", "[text-highlight]")
{
    Env e;
    FakeHighlightText text(Lines(400, "x 1"));
    std::uint64_t now = 0;
    SyntaxLimits l;
    l.syncCatchUpLines = 1000;
    l.syncCatchUpBudgetUs = 1000;
    HighlightCache cache(text, e.grammar, e.Services([&now] { return now += 100; }), l);
    cache.BeginFrame(0, 300);
    CHECK(cache.Line(300) == nullptr);
    CHECK(cache.Stats().syncLinesThisFrame > 0u);
    CHECK(cache.Stats().syncLinesThisFrame < 20u);
    CHECK(cache.Stats().syncUsThisFrame <= 1000u + 300u);   // at most one step past the budget
}

TEST_CASE("HighlightCache: an edit that does not change the state re-tokenizes one line (convergence stop)", "[text-highlight]")
{
    Env e;
    FakeHighlightText text(Lines(100, "x \"abc\" 1"));
    HighlightCache cache(text, e.grammar, e.Services(), Generous());
    cache.BeginFrame(0, 99);
    REQUIRE(cache.Line(99) != nullptr);
    text.Insert(text.RowStart(50) + 4, "Z");   // inside the string on row 50
    cache.BeginFrame(0, 99);
    REQUIRE(cache.Line(99) != nullptr);
    CHECK(cache.Stats().syncLinesThisFrame == 1u);
    CHECK(ReadyRowsMatchFull(cache, text, *e.grammar, 0));
}

TEST_CASE("HighlightCache: an edit that opens a comment re-tokenizes everything below it", "[text-highlight]")
{
    Env e;
    FakeHighlightText text(Lines(100, "x 1"));
    HighlightCache cache(text, e.grammar, e.Services(), Generous());
    cache.BeginFrame(0, 99);
    REQUIRE(cache.Line(99) != nullptr);
    text.Insert(text.RowStart(20), "/*");
    cache.BeginFrame(0, 99);
    REQUIRE(cache.Line(99) != nullptr);
    CHECK(cache.Stats().syncLinesThisFrame == 80u);
    CHECK(ReadyRowsMatchFull(cache, text, *e.grammar, 0));
    text.Insert(text.RowEnd(30), "*/");          // close it again on row 30
    cache.BeginFrame(0, 99);
    REQUIRE(cache.Line(99) != nullptr);
    CHECK(cache.Stats().syncLinesThisFrame == 70u);  // rows 31.. were stored in the comment state: none converges
    CHECK(ReadyRowsMatchFull(cache, text, *e.grammar, 0));
}

TEST_CASE("HighlightCache: inserted and deleted rows shift the cache; only the edited rows are re-tokenized", "[text-highlight]")
{
    Env e;
    FakeHighlightText text(Lines(100, "x 1"));
    HighlightCache cache(text, e.grammar, e.Services(), Generous());
    cache.BeginFrame(0, 99);
    REQUIRE(cache.Line(99) != nullptr);
    text.Insert(text.RowEnd(10), "\nif 2\nelse 3");   // +2 rows after row 10
    cache.BeginFrame(0, 101);
    REQUIRE(cache.RowCount() == 102u);
    REQUIRE(cache.Line(101) != nullptr);
    CHECK(cache.Stats().syncLinesThisFrame == 3u);
    CHECK(ReadyRowsMatchFull(cache, text, *e.grammar, 0));
    text.Replace({ text.RowStart(40), text.RowStart(45) }, "");   // delete 5 rows
    cache.BeginFrame(0, 96);
    REQUIRE(cache.RowCount() == 97u);
    REQUIRE(cache.Line(96) != nullptr);
    CHECK(cache.Stats().syncLinesThisFrame == 1u);
    CHECK(ReadyRowsMatchFull(cache, text, *e.grammar, 0));
}

TEST_CASE("HighlightCache: a gap in the edit log resets instead of guessing", "[text-highlight]")
{
    Env e;
    FakeHighlightText text(Lines(30, "x 1"));
    HighlightCache cache(text, e.grammar, e.Services(), Generous());
    cache.BeginFrame(0, 29);
    REQUIRE(cache.Line(29) != nullptr);
    text.Insert(0, "/*");
    text.ForgetLog();
    cache.BeginFrame(0, 29);
    CHECK(cache.Stats().resets == 2u);   // construction + the gap
    REQUIRE(cache.Line(29) != nullptr);
    CHECK(ReadyRowsMatchFull(cache, text, *e.grammar, 0));
}

TEST_CASE("HighlightCache: over a real TextBuffer, a log that no longer covers the cache's version resets", "[text-highlight]")
{
    Env e;
    TextBuffer buffer(Rope::FromUtf8(Lines(30, "x 1")));
    BufferHighlightText text(buffer);
    HighlightCache cache(text, e.grammar, e.Services(), Generous());
    cache.BeginFrame(0, 29);
    REQUIRE(cache.Line(29) != nullptr);
    const std::uint64_t seen = buffer.Version();
    SelectionSet sels;
    const std::vector<EditOp> ops{ EditOp{ ByteRange{ 0, 0 }, "1" } };
    for (int i = 0; i < 9000; ++i)   // past TE1's trim point: the log keeps 4096 batches, trimmed once it exceeds 2 x 4096
    {
        buffer.BeginTransaction(sels);
        buffer.Edit(ops);
        buffer.EndTransaction(sels);
    }
    REQUIRE_FALSE(buffer.EditLogCovers(seen));
    CHECK_FALSE(text.EditLogCovers(seen));   // the adapter forwards
    cache.BeginFrame(0, 29);
    CHECK(cache.Stats().resets == 2u);       // construction + the uncovered log
    CHECK(cache.SyncedVersion() == buffer.Version());
    REQUIRE(cache.Line(29) != nullptr);
}

TEST_CASE("HighlightCache: a stateful grammar above syntaxMaxMB is disabled; a line-local one is not", "[text-highlight]")
{
    Env e;
    FakeHighlightText text(Lines(400, "[2026-10-07 02:54:08.554] [Arcane] [warning] [nri] \"open quote"));
    SyntaxLimits l = Generous();
    l.syntaxMaxBytes = 1024;
    HighlightCache stateful(text, e.grammar, e.Services(), l);
    stateful.BeginFrame(390, 399);
    CHECK_FALSE(stateful.Enabled());
    CHECK(stateful.Line(399) == nullptr);

    const GrammarSnapshot log = CompileTestGrammar(R"({"format":"arcsyntax","version":1,"name":"Log","scope":"text.log","lineLocal":true,
        "patterns":[{"match":"^\\[[^\\]]+\\]","scope":"constant.other.timestamp.log"},{"begin":"\"","end":"\"","scope":"string.quoted.log"}]})", e.scopes);
    HighlightCache local(text, log, e.Services(), l);
    local.BeginFrame(390, 399);
    CHECK(local.Enabled());
    const LineTokens* row = local.Line(399);   // deep in a file above the limit (spec s11.2)
    REQUIRE(row != nullptr);
    CHECK(DescribeRuns(*row, e.scopes) == "0:constant.other.timestamp.log 25: 51:string.quoted.log");
    CHECK(row->endState == StateTable::kRoot);   // the open quote is force-closed at the end of the line
}

TEST_CASE("HighlightCache: a 40 MB single line is capped and the next line highlights from the root", "[text-highlight]")
{
    Env e;
    std::string big = "/* ";
    big.append(40u * 1024u * 1024u, 'x');
    FakeHighlightText text(big + "\n12");
    SyntaxLimits l = Generous();
    l.longLineMaxBytes = 65536;
    HighlightCache cache(text, e.grammar, e.Services(), l);
    cache.BeginFrame(0, 1);
    const LineTokens* first = cache.Line(0);
    REQUIRE(first != nullptr);
    CHECK(first->capped);
    REQUIRE(first->runs.size() == 2u);
    CHECK(first->runs.back().byteStart == 65536u);
    CHECK(first->runs.back().scope == 0u);
    const LineTokens* second = cache.Line(1);
    REQUIRE(second != nullptr);
    CHECK(DescribeRuns(*second, e.scopes) == "0:constant.numeric.blocky");
}

TEST_CASE("HighlightCache: a row cut short by the per-line budget is not ready; the frontier waits at it until it completes", "[text-highlight]")
{
    Env e;
    std::string dense;
    for (int i = 0; i < 400; ++i) dense += "if 12 ";   // 800 tokenizer steps
    FakeHighlightText text("x 1\nx 1\n" + dense + "\nx 1\nx 1");
    std::uint64_t now = 0;
    SyntaxLimits l;
    l.syncCatchUpLines = 3;          // three tokenize-or-resume steps per frame
    l.tokenizeLineBudgetUs = 50;     // ~80 steps per slice at 10 us per clock read: the dense row needs ~10 slices
    HighlightCache cache(text, e.grammar, e.Services([&now] { return now += 10; }), l);
    cache.BeginFrame(0, 4);
    CHECK(cache.Line(2) == nullptr);   // rows 0 and 1, then one slice of row 2: the frame is spent
    CHECK(cache.Frontier() == 2u);     // the partial row holds the frontier
    CHECK(cache.Peek(1) != nullptr);
    CHECK(cache.Peek(2) == nullptr);   // never handed out partial
    int frames = 0;
    for (; frames < 200 && cache.Line(2) == nullptr; ++frames)
    {
        CHECK(cache.Frontier() == 2u);
        cache.BeginFrame(0, 4);
    }
    CHECK(frames > 1);                 // it really took several frames of resumes
    REQUIRE(cache.Line(2) != nullptr);
    CHECK_FALSE(cache.Line(2)->partial);
    REQUIRE(cache.Line(4) != nullptr);
    CHECK(cache.Frontier() == cache.RowCount());
    CHECK(ReadyRowsMatchFull(cache, text, *e.grammar, 0));
}

TEST_CASE("HighlightCache: a partial LAST row is resumed and becomes ready", "[text-highlight]")
{
    Env e;
    std::string dense;
    for (int i = 0; i < 400; ++i) dense += "if 12 ";
    FakeHighlightText text("x 1\n" + dense);
    std::uint64_t now = 0;
    SyntaxLimits l;
    l.syncCatchUpLines = 2;
    l.tokenizeLineBudgetUs = 50;
    HighlightCache cache(text, e.grammar, e.Services([&now] { return now += 10; }), l);
    int frames = 0;
    for (; frames < 200 && cache.Frontier() < cache.RowCount(); ++frames)
    {
        cache.BeginFrame(0, 1);
        (void)cache.Line(1);
        if (cache.Frontier() < cache.RowCount()) CHECK(cache.Peek(1) == nullptr);
    }
    CHECK(frames > 1);
    CHECK(cache.Frontier() == cache.RowCount());   // no row after it to carry a checkpoint: the checkpoint stays AT it
    REQUIRE(cache.Peek(1) != nullptr);
    CHECK_FALSE(cache.Peek(1)->partial);
    CHECK(ReadyRowsMatchFull(cache, text, *e.grammar, 0));
}

TEST_CASE("HighlightCache: a line-local row cut short by the budget draws plain until a later request completes it", "[text-highlight]")
{
    Env e;
    const GrammarSnapshot ll = CompileTestGrammar(R"({"format":"arcsyntax","version":1,"name":"Ll","scope":"text.ll","lineLocal":true,
        "patterns":[{"match":"[0-9]+","scope":"constant.numeric.ll"},{"match":"[a-z]+","scope":"keyword.ll"}]})", e.scopes);
    std::string dense;
    for (int i = 0; i < 400; ++i) dense += "if 12 ";
    FakeHighlightText text(dense);
    std::uint64_t now = 0;
    SyntaxLimits l = Generous();
    l.tokenizeLineBudgetUs = 50;
    HighlightCache cache(text, ll, e.Services([&now] { return now += 10; }), l);
    cache.BeginFrame(0, 0);
    CHECK(cache.Line(0) == nullptr);   // one slice, then plain
    CHECK(cache.Peek(0) == nullptr);
    int requests = 1;
    for (; requests < 200 && cache.Line(0) == nullptr; ++requests) cache.BeginFrame(0, 0);
    CHECK(requests > 2);
    REQUIRE(cache.Peek(0) != nullptr);
    CHECK(ReadyRowsMatchFull(cache, text, *ll, 0));
}

TEST_CASE("HighlightCache: a regex-limit change resets the cache; a budget change does not", "[text-highlight]")
{
    Env e;
    FakeHighlightText text(Lines(30, "x 1"));
    SyntaxLimits l = Generous();
    HighlightCache cache(text, e.grammar, e.Services(), l);
    cache.BeginFrame(0, 29);
    REQUIRE(cache.Line(29) != nullptr);
    l.tokenizeLineBudgetUs = 500;      // budgets never change a row's final tokens (TE3-11)
    cache.SetLimits(l);
    CHECK(cache.Stats().resets == 1u);
    CHECK(cache.Peek(29) != nullptr);
    l.regex.matchLimit = 5000;         // decides which rules a line skips (spec s4.2)
    cache.SetLimits(l);
    CHECK(cache.Stats().resets == 2u);
    CHECK(cache.Peek(0) == nullptr);   // plain until re-tokenized under the new limits
    cache.BeginFrame(0, 29);
    REQUIRE(cache.Line(29) != nullptr);
    CHECK(e.ui.Limits().matchLimit == 5000u);   // the UI scratch tokenized under the cache's limits
    CHECK(ReadyRowsMatchFull(cache, text, *e.grammar, 0, l.regex));
    l.regex.depthLimit = 900;
    cache.SetLimits(l);
    CHECK(cache.Stats().resets == 3u);
}

TEST_CASE("HighlightCache: a grammar change makes every row plain until re-tokenized", "[text-highlight]")
{
    Env e;
    FakeHighlightText text(Lines(20, "if 1"));
    HighlightCache cache(text, e.grammar, e.Services(), Generous());
    cache.BeginFrame(0, 19);
    REQUIRE(cache.Line(19) != nullptr);
    const GrammarSnapshot other = CompileTestGrammar(R"({"format":"arcsyntax","version":1,"name":"Other","scope":"source.o",
        "patterns":[{"match":"[0-9]+","scope":"constant.numeric.other"}]})", e.scopes, 2);
    cache.SetGrammar(other);
    CHECK(cache.Peek(0) == nullptr);
    cache.BeginFrame(0, 19);
    REQUIRE(cache.Line(0) != nullptr);
    CHECK(DescribeRuns(*cache.Line(0), e.scopes) == "0: 3:constant.numeric.other");
}

TEST_CASE("HighlightCache: a partial row is never resumed under a different cap; a cap change re-tokenizes it from the start", "[text-highlight]")
{
    // Carry -> TE3-14: ResumeLine assumes the TokenizeOptions (cap, limits) a row started with.
    Env e;
    std::string dense;
    for (int i = 0; i < 400; ++i) dense += "if 12 ";
    FakeHighlightText text("x 1\n" + dense + "\nx 1");
    std::uint64_t now = 0;
    SyntaxLimits l;
    l.syncCatchUpLines = 2;
    l.tokenizeLineBudgetUs = 50;
    HighlightCache cache(text, e.grammar, e.Services([&now] { return now += 10; }), l);
    cache.BeginFrame(0, 2);
    CHECK(cache.Line(1) == nullptr);   // row 0, then one slice of row 1: partial, holding the frontier
    REQUIRE(cache.Frontier() == 1u);
    l.longLineMaxBytes = 100;          // the cap changes while row 1 is partial
    cache.SetLimits(l);
    CHECK(cache.Stats().resets == 2u);
    CHECK(cache.Frontier() == 0u);     // the partial row was discarded, not kept for a resume under the new cap
    for (int frames = 0; frames < 200 && cache.Frontier() < cache.RowCount(); ++frames)
    {
        cache.BeginFrame(0, 2);
        (void)cache.Line(cache.Frontier());   // always within syncCatchUpLines of the frontier
    }
    REQUIRE(cache.Frontier() == cache.RowCount());
    REQUIRE(cache.Peek(1) != nullptr);
    CHECK(cache.Peek(1)->capped);
    CHECK(ReadyRowsMatchFull(cache, text, *e.grammar, 100));
}
