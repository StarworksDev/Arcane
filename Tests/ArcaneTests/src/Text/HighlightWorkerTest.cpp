#include <catch2/catch_test_macros.hpp>

#include "Helpers/TextGrammarFixtures.hpp"
#include "Helpers/TextHighlightFixtures.hpp"
#include <Arcane/Text/Syntax/HighlightWorker.hpp>

#include <chrono>

using namespace Arcane::Text;
using namespace Arcane::Test;

namespace
{
    std::string Lines(std::uint32_t n, std::string_view line)
    {
        std::string s;
        for (std::uint32_t i = 0; i < n; ++i) { s += line; if (i + 1 < n) s += '\n'; }
        return s;
    }

    HighlightJob MakeJob(const Rope& rope, const GrammarSnapshot& g, std::shared_ptr<StateTable> states,
                         std::uint32_t startRow, std::uint32_t endRow, StateId startState = StateTable::kRoot)
    {
        HighlightJob j;
        j.ticket = 1;
        j.epoch = 1;
        j.snapshot = RopeSnapshot{ rope, 7 };
        j.grammar = g;
        j.states = std::move(states);
        j.startRow = startRow;
        j.endRow = endRow;
        j.startState = startState;
        j.results = std::make_shared<HighlightResultQueue>();
        return j;
    }
}

TEST_CASE("RunHighlightJob: tokenizes the range and stamps version, epoch and grammar version", "[text-worker]")
{
    ScopeTable scopes;
    const GrammarSnapshot g = CompileTestGrammar(kBlockyGrammar, scopes, 5);
    const Rope rope = Rope::FromUtf8(Lines(40, "if \"a\" /* b"));
    MatchScratch scratch{ RegexLimits{} };
    const HighlightResult r = RunHighlightJob(MakeJob(rope, g, std::make_shared<StateTable>(), 0, 40), scratch, {});
    CHECK(r.version == 7u);
    CHECK(r.epoch == 1u);
    CHECK(r.grammarVersion == 5u);
    CHECK(r.firstRow == 0u);
    REQUIRE(r.rows.size() == 40u);
    const auto full = FullTokenize(rope, *g, 0);
    for (std::size_t i = 0; i < 40; ++i) CHECK(RunsEqual(r.rows[i].tokens, full[i]));
    CHECK_FALSE(r.converged);
}

TEST_CASE("RunHighlightJob: the frame budget ends a slice between rows; slices concatenate to the full result", "[text-worker]")
{
    ScopeTable scopes;
    const GrammarSnapshot g = CompileTestGrammar(kBlockyGrammar, scopes);
    const Rope rope = Rope::FromUtf8(Lines(200, "x 1 \"s\""));
    auto states = std::make_shared<StateTable>();
    MatchScratch scratch{ RegexLimits{} };
    std::uint64_t now = 0;
    const std::function<std::uint64_t()> clock = [&now] { return now += 10; };
    std::vector<HighlightRowResult> all;
    std::uint32_t start = 0;
    StateId state = StateTable::kRoot;
    int slices = 0;
    while (start < 200 && slices < 100)
    {
        HighlightJob j = MakeJob(rope, g, states, start, 200, state);
        j.limits.highlightFrameBudgetUs = 300;
        HighlightResult r = RunHighlightJob(j, scratch, clock);
        REQUIRE_FALSE(r.rows.empty());
        CHECK(r.rows.size() < 200u);
        start += static_cast<std::uint32_t>(r.rows.size());
        state = r.rows.back().tokens.endState;
        for (auto& row : r.rows) all.push_back(std::move(row));
        ++slices;
    }
    CHECK(slices > 1);
    const auto full = FullTokenize(rope, *g, 0);
    REQUIRE(all.size() == 200u);
    for (std::size_t i = 0; i < 200; ++i) CHECK(RunsEqual(all[i].tokens, full[i]));
}

TEST_CASE("RunHighlightJob: stops as soon as a computed start state equals the cache's (convergence)", "[text-worker]")
{
    ScopeTable scopes;
    const GrammarSnapshot g = CompileTestGrammar(kBlockyGrammar, scopes);
    const Rope rope = Rope::FromUtf8(Lines(30, "x 1"));
    auto states = std::make_shared<StateTable>();
    MatchScratch scratch{ RegexLimits{} };
    HighlightJob j = MakeJob(rope, g, states, 5, 30);
    j.knownStarts.assign(24, StateTable::kRoot);   // rows 6..29 already start at the root
    const HighlightResult r = RunHighlightJob(j, scratch, {});
    CHECK(r.converged);
    CHECK(r.rows.size() == 1u);
    j.knownStarts.assign(24, kNoState);           // nothing known: no early stop
    CHECK(RunHighlightJob(j, scratch, {}).rows.size() == 25u);
}

TEST_CASE("RunHighlightJob: a partial row is resumed from the job's resume tokens", "[text-worker]")
{
    ScopeTable scopes;
    const GrammarSnapshot g = CompileTestGrammar(kBlockyGrammar, scopes);
    std::string line;
    for (int i = 0; i < 300; ++i) line += "if 12 ";
    const Rope rope = Rope::FromUtf8(line + "\n7");
    auto states = std::make_shared<StateTable>();
    MatchScratch scratch{ RegexLimits{} };
    std::uint64_t now = 0;
    const std::function<std::uint64_t()> clock = [&now] { return now += 10; };
    Tokenizer t(*g, *states, scratch);
    TokenizeOptions opt;
    opt.lineBudgetUs = 100;
    opt.clock = &clock;
    LineTokens partial = t.TokenizeLine(line, StateTable::kRoot, opt);
    REQUIRE(partial.partial);
    HighlightJob j = MakeJob(rope, g, states, 0, 2);
    j.resume = partial;
    const HighlightResult r = RunHighlightJob(j, scratch, {});
    REQUIRE(r.rows.size() == 2u);
    const auto full = FullTokenize(rope, *g, 0);
    CHECK(RunsEqual(r.rows[0].tokens, full[0]));
    CHECK(RunsEqual(r.rows[1].tokens, full[1]));
}

TEST_CASE("RunHighlightJob: the job keeps its grammar alive after everyone else dropped it", "[text-worker]")
{
    ScopeTable scopes;
    GrammarSnapshot g = CompileTestGrammar(kBlockyGrammar, scopes);
    const Rope rope = Rope::FromUtf8(Lines(10, "if 1"));
    MatchScratch scratch{ RegexLimits{} };
    HighlightJob j = MakeJob(rope, g, std::make_shared<StateTable>(), 0, 10);
    g.reset();   // a reload dropped the registry's and the cache's references
    CHECK(j.grammar.use_count() == 1);
    CHECK(RunHighlightJob(j, scratch, {}).rows.size() == 10u);
}

TEST_CASE("ThreadedHighlightExecutor: results reach each job's own queue; destruction with queued work does not hang", "[text-worker]")
{
    ScopeTable scopes;
    const GrammarSnapshot g = CompileTestGrammar(kBlockyGrammar, scopes);
    const Rope rope = Rope::FromUtf8(Lines(500, "if \"x\" 1"));
    {
        ThreadedHighlightExecutor exec;
        HighlightJob a = MakeJob(rope, g, std::make_shared<StateTable>(), 0, 500);
        HighlightJob b = MakeJob(rope, g, std::make_shared<StateTable>(), 100, 200);
        b.urgent = true;
        const auto qa = a.results, qb = b.results;
        exec.Submit(std::move(a));
        exec.Submit(std::move(b));
        exec.WaitIdle();
        const auto ra = qa->TakeAll(), rb = qb->TakeAll();
        REQUIRE(ra.size() == 1u);
        REQUIRE(rb.size() == 1u);
        CHECK(ra[0].rows.size() == 500u);
        CHECK(rb[0].firstRow == 100u);
    }
    {
        ThreadedHighlightExecutor exec;
        for (int i = 0; i < 20; ++i) exec.Submit(MakeJob(rope, g, std::make_shared<StateTable>(), 0, 500));
    }   // destructor: stop requested, pending jobs dropped, thread joined
    SUCCEED();
}

TEST_CASE("ManualHighlightExecutor: holds jobs until run, in submission order", "[text-worker]")
{
    ScopeTable scopes;
    const GrammarSnapshot g = CompileTestGrammar(kBlockyGrammar, scopes);
    const Rope rope = Rope::FromUtf8(Lines(10, "if 1"));
    ManualHighlightExecutor exec;
    HighlightJob j = MakeJob(rope, g, std::make_shared<StateTable>(), 0, 10);
    const auto q = j.results;
    exec.Submit(std::move(j));
    CHECK(exec.Pending() == 1u);
    CHECK(q->Empty());
    CHECK(exec.RunNext());
    CHECK(exec.Pending() == 0u);
    CHECK_FALSE(q->Empty());
    CHECK_FALSE(exec.RunNext());
}

TEST_CASE("RunHighlightJob: the result holds the grammar and state table its StateIds and resume data point into", "[text-worker]")
{
    // Carry TE3-14/TE3-15: every holder of StateTable data also holds the GrammarSnapshot its frames point into.
    ScopeTable scopes;
    GrammarSnapshot g = CompileTestGrammar(kBlockyGrammar, scopes);
    const Rope rope = Rope::FromUtf8(Lines(4, "if \"a\" /* b"));
    auto states = std::make_shared<StateTable>();
    MatchScratch scratch{ RegexLimits{} };
    HighlightResult r = RunHighlightJob(MakeJob(rope, g, states, 0, 4), scratch, {});
    CHECK(r.grammar == g);
    CHECK(r.states == states);
    const CompiledGrammar* raw = g.get();
    g.reset();
    states.reset();
    REQUIRE(r.grammar);
    CHECK(r.grammar.get() == raw);   // still alive: the result keeps it
    CHECK(r.states.use_count() == 1);
}
