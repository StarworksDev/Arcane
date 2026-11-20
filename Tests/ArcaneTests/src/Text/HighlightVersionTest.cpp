#include <catch2/catch_test_macros.hpp>

#include "Helpers/TextGrammarFixtures.hpp"
#include "Helpers/TextHighlightFixtures.hpp"
#include <Arcane/Text/Core/Selection.hpp>
#include <Arcane/Text/Core/TextBuffer.hpp>
#include <Arcane/Text/Syntax/HighlightCache.hpp>
#include <Arcane/Text/Syntax/HighlightWorker.hpp>

#include <chrono>
#include <condition_variable>
#include <mutex>
#include <thread>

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

    struct Env
    {
        ScopeTable scopes;
        GrammarSnapshot grammar = CompileTestGrammar(kBlockyGrammar, scopes);
        MatchScratch ui{ RegexLimits{} };
        HighlightCache::Services Services(IHighlightExecutor* exec)
        {
            HighlightCache::Services s;
            s.uiScratch = &ui;
            s.executor = exec;
            return s;
        }
    };

    SyntaxLimits WorkerOnly()
    {
        SyntaxLimits l;
        l.syncCatchUpLines = 0;   // the UI never tokenizes: every row comes from the worker
        return l;
    }

    // Records which thread each report arrived on (the cache must forward worker reports on the UI thread).
    struct ThreadRecordingSink final : ISyntaxProblemSink
    {
        std::vector<std::thread::id> threads;
        std::vector<std::string> hits;
        void RegexLimitHit(const CompiledGrammar& grammar, std::uint32_t ruleIndex, std::string_view which) override
        {
            threads.push_back(std::this_thread::get_id());
            hits.push_back(grammar.Name() + "#" + std::to_string(ruleIndex) + ":" + std::string(which));
        }
    };

    constexpr std::string_view kBadGrammar = R"j({"format":"arcsyntax","version":1,"name":"Bad","scope":"source.bad",
        "patterns":[{"match":"(a+)+$","scope":"invalid.bad"},{"match":"[0-9]+","scope":"constant.numeric.bad"}]})j";
}

TEST_CASE("Version discipline: rows above the earliest edit since the job's version are applied", "[text-highlight][text-worker]")
{
    Env e;
    ManualHighlightExecutor exec;
    FakeHighlightText text(Lines(300, "n = 1"));
    HighlightCache cache(text, e.grammar, e.Services(&exec), WorkerOnly());
    cache.BeginFrame(0, 49);
    REQUIRE(exec.Pending() == 1u);
    CHECK(exec.Job(0).endRow == 100u);                     // visible end + a visible-height margin
    text.Insert(text.RowStart(60) + 4, "2");               // edit row 60 while the job is held
    exec.RunNext();                                        // the job ran on the version before the edit
    cache.BeginFrame(0, 49);
    CHECK(cache.Stats().resultsApplied == 1u);
    CHECK(cache.Frontier() == 60u);                        // 0..59 applied; 60 is edited; 61.. wait behind it
    CHECK(cache.Peek(59) != nullptr);
    CHECK(cache.Peek(61) == nullptr);
    CHECK(ReadyRowsMatchFull(cache, text, *e.grammar, 0));
    REQUIRE(exec.Pending() == 1u);
    CHECK(exec.Job(0).startRow == 60u);
    exec.RunNext();
    cache.BeginFrame(0, 49);
    CHECK(cache.Frontier() >= 100u);                       // row 60 converged: 61..99 became ready by compares
    CHECK(ReadyRowsMatchFull(cache, text, *e.grammar, 0));
}

TEST_CASE("Version discipline: rows below an edit are applied shifted only when the edit converged", "[text-highlight][text-worker]")
{
    Env e;
    ManualHighlightExecutor exec;
    FakeHighlightText text(Lines(300, "n = 1"));
    HighlightCache cache(text, e.grammar, e.Services(&exec), WorkerOnly());
    cache.BeginFrame(0, 99);                               // job: rows 0..199
    text.Insert(text.RowEnd(30), "\nif 2\nelse 3");        // +2 rows after row 30: converging
    exec.RunNext();
    cache.BeginFrame(0, 99);
    CHECK(cache.Frontier() == 30u);
    REQUIRE(exec.Pending() == 1u);
    exec.RunNext();                                        // re-tokenizes 30..32, converges at 33
    cache.BeginFrame(0, 99);
    CHECK(cache.Frontier() >= 202u);                       // the shifted rows 33..201 were kept
    CHECK(ReadyRowsMatchFull(cache, text, *e.grammar, 0));

    // A non-converging edit: open a comment at row 10 while a job is held.
    cache.BeginFrame(0, 299);
    while (exec.Pending()) { exec.RunNext(); cache.BeginFrame(0, 299); }
    REQUIRE(cache.Frontier() == cache.RowCount());
    text.Insert(text.RowStart(10), "/*");
    cache.BeginFrame(0, 299);
    exec.RunAll();
    cache.BeginFrame(0, 299);
    CHECK(ReadyRowsMatchFull(cache, text, *e.grammar, 0));   // never stale, at every step
    for (int i = 0; i < 10 && cache.Frontier() < cache.RowCount(); ++i) { exec.RunAll(); cache.BeginFrame(0, 299); }
    CHECK(cache.Frontier() == cache.RowCount());
    CHECK(ReadyRowsMatchFull(cache, text, *e.grammar, 0));
}

TEST_CASE("No starvation: Follow appending every frame still colours every row above", "[text-highlight][text-worker]")
{
    Env e;
    std::uint64_t now = 0;
    ManualHighlightExecutor exec([&now] { return now += 10; });   // 10 us per clock read
    FakeHighlightText text(Lines(2000, "x 1 \"s\""));
    SyntaxLimits l = WorkerOnly();
    l.highlightFrameBudgetUs = 500;                              // ~50 rows per slice
    HighlightCache cache(text, e.grammar, e.Services(&exec), l);
    int frames = 0;
    for (; frames < 100 && cache.Frontier() + 2 < cache.RowCount(); ++frames)
    {
        text.Append("\ntick 1");                                  // the log grows every frame
        const std::uint32_t last = text.Rows() - 1;
        cache.BeginFrame(last > 40 ? last - 40 : 0, last);
        exec.RunNext();                                           // the slice runs on this frame's version...
    }                                                             // ...and lands next frame, one append later
    CHECK(frames < 60);                                           // ~40 slices of 50 rows + slack
    CHECK(cache.Frontier() + 2 >= cache.RowCount());
    CHECK(ReadyRowsMatchFull(cache, text, *e.grammar, 0));
}

TEST_CASE("No starvation: steady typing at the end still colours every row above", "[text-highlight][text-worker]")
{
    Env e;
    std::uint64_t now = 0;
    ManualHighlightExecutor exec([&now] { return now += 10; });
    FakeHighlightText text(Lines(2000, "x 1 \"s\""));
    SyntaxLimits l = WorkerOnly();
    l.highlightFrameBudgetUs = 500;
    HighlightCache cache(text, e.grammar, e.Services(&exec), l);
    int frames = 0;
    for (; frames < 100 && cache.Frontier() + 1 < cache.RowCount(); ++frames)
    {
        text.Insert(text.RowEnd(text.Rows() - 1), "z");          // typing on the last line every frame
        cache.BeginFrame(text.Rows() - 41, text.Rows() - 1);
        exec.RunNext();
    }
    CHECK(frames < 60);
    CHECK(cache.Frontier() + 1 >= cache.RowCount());
    CHECK(ReadyRowsMatchFull(cache, text, *e.grammar, 0));
}

TEST_CASE("Far jump: plain first, the worker fills it in, UI catch-up stays within its bounds", "[text-highlight][text-worker]")
{
    Env e;
    std::uint64_t now = 0;
    ManualHighlightExecutor exec([&now] { return now += 10; });
    FakeHighlightText text(Lines(5000, "if 12 \"s\""));
    SyntaxLimits l;
    l.syncCatchUpLines = 200;
    l.syncCatchUpBudgetUs = 2000;
    l.highlightFrameBudgetUs = 5000;
    HighlightCache cache(text, e.grammar, e.Services(&exec), l);
    cache.BeginFrame(4800, 4840);
    CHECK(cache.Line(4800) == nullptr);                          // Ctrl+End: plain
    CHECK(cache.Stats().syncLinesThisFrame == 0u);
    std::uint32_t maxLines = 0;
    int frames = 0;
    for (; frames < 200 && cache.Line(4800) == nullptr; ++frames)
    {
        exec.RunNext();
        cache.BeginFrame(4800, 4840);
        (void)cache.Line(4800);
        maxLines = std::max(maxLines, cache.Stats().syncLinesThisFrame);
        CHECK(cache.Stats().syncUsThisFrame <= l.syncCatchUpBudgetUs + 1000u);
    }
    CHECK(cache.Line(4800) != nullptr);
    CHECK(maxLines <= l.syncCatchUpLines);
    CHECK(cache.Stats().jobsSubmitted > 1u);
    CHECK(ReadyRowsMatchFull(cache, text, *e.grammar, 0));
}

TEST_CASE("Grammar reload: results from the old grammar are discarded; the held old snapshot stays valid", "[text-highlight][text-worker]")
{
    Env e;
    ManualHighlightExecutor exec;
    FakeHighlightText text(Lines(50, "if 1"));
    HighlightCache cache(text, e.grammar, e.Services(&exec), WorkerOnly());
    cache.BeginFrame(0, 49);
    REQUIRE(exec.Pending() == 1u);
    const GrammarSnapshot v2 = CompileTestGrammar(R"({"format":"arcsyntax","version":1,"name":"Blocky","scope":"source.blocky",
        "patterns":[{"match":"[0-9]+","scope":"constant.numeric.v2"}]})", e.scopes, 2);
    cache.SetGrammar(v2);
    e.grammar.reset();                                    // only the held job keeps v1 alive now
    exec.RunNext();                                       // runs on v1 without touching freed memory
    cache.BeginFrame(0, 49);
    CHECK(cache.Stats().resultsDiscarded == 1u);
    CHECK(cache.Peek(0) == nullptr);
    exec.RunAll();
    cache.BeginFrame(0, 49);
    REQUIRE(cache.Peek(0) != nullptr);
    CHECK(DescribeRuns(*cache.Peek(0), e.scopes) == "0: 3:constant.numeric.v2");
}

TEST_CASE("Partial rows: the worker's completed row replaces a partial frontier row; a partial last row completes", "[text-highlight][text-worker]")
{
    Env e;
    std::uint64_t now = 0;
    const std::function<std::uint64_t()> clock = [&now] { return now += 10; };
    ManualHighlightExecutor exec(clock);
    std::string dense;
    for (int i = 0; i < 400; ++i) dense += "if 12 ";   // 800 tokenizer steps
    for (const bool denseLast : { false, true })
    {
        FakeHighlightText text(denseLast ? Lines(10, "x 1") + "\n" + dense
                                         : Lines(10, "x 1") + "\n" + dense + "\n" + Lines(10, "x 1"));
        SyntaxLimits l = WorkerOnly();
        l.tokenizeLineBudgetUs = 50;      // the dense row 10 needs ~10 slices...
        l.highlightFrameBudgetUs = 200;   // ...and no single job finishes it
        HighlightCache::Services s = e.Services(&exec);
        s.clock = clock;
        HighlightCache cache(text, e.grammar, s, l);
        bool sawFrontierAtDenseRow = false;
        int frames = 0;
        for (; frames < 300 && cache.Frontier() < cache.RowCount(); ++frames)
        {
            cache.BeginFrame(0, cache.RowCount() - 1);
            if (cache.Frontier() == 10u)
            {
                sawFrontierAtDenseRow = true;
                CHECK(cache.Peek(10) == nullptr);   // the partial row holds the frontier and is never ready
            }
            CHECK(ReadyRowsMatchFull(cache, text, *e.grammar, 0));
            exec.RunNext();
        }
        CHECK(sawFrontierAtDenseRow);
        CHECK(frames < 300);
        CHECK(cache.Frontier() == cache.RowCount());   // past the dense row, and the dense LAST row completed too
        CHECK(ReadyRowsMatchFull(cache, text, *e.grammar, 0));
    }
}

TEST_CASE("Threaded worker: a real thread colours a document to the end", "[text-highlight][text-worker]")
{
    Env e;
    ThreadedHighlightExecutor exec;
    FakeHighlightText text(Lines(3000, "if 12 \"s\" /* c */"));
    SyntaxLimits l = WorkerOnly();
    l.highlightFrameBudgetUs = 4000;
    HighlightCache cache(text, e.grammar, e.Services(&exec), l);
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(20);
    while (cache.Frontier() < cache.RowCount() && std::chrono::steady_clock::now() < deadline)
    {
        cache.BeginFrame(0, 2999);
        exec.WaitIdle();
    }
    CHECK(cache.Frontier() == cache.RowCount());
    CHECK(ReadyRowsMatchFull(cache, text, *e.grammar, 0));
}

// ---- Carries into TE3-16 (ledger 658, 673, 680-681) ----

TEST_CASE("MapRowForward: rows above an edit stay, rows inside it are dropped, rows below shift by +/- rowDelta", "[text-highlight]")
{
    const EditLogEntry grow{ 2, 10, 12, 3 };     // rows 10..12 became 10..15
    const EditLogEntry shrink{ 3, 20, 25, -4 };  // rows 20..25 became 20..21 (negative rowDelta)
    const std::vector<EditLogEntry> one{ grow };
    CHECK(MapRowForward(9, one) == 9u);
    CHECK_FALSE(MapRowForward(10, one).has_value());   // inside the edited span
    CHECK_FALSE(MapRowForward(12, one).has_value());
    CHECK(MapRowForward(13, one) == 16u);
    const std::vector<EditLogEntry> neg{ shrink };
    CHECK(MapRowForward(19, neg) == 19u);
    CHECK_FALSE(MapRowForward(20, neg).has_value());
    CHECK_FALSE(MapRowForward(23, neg).has_value());
    CHECK_FALSE(MapRowForward(25, neg).has_value());
    CHECK(MapRowForward(26, neg) == 22u);
    CHECK(MapRowForward(40, neg) == 36u);
    // Each entry is in the coordinates the one before it left (TE1 contract (b)).
    const std::vector<EditLogEntry> both{ grow, shrink };
    CHECK(MapRowForward(13, both) == 16u);               // 13 -> 16: above the second edit
    CHECK_FALSE(MapRowForward(18, both).has_value());    // 18 -> 21: inside the second edit
    CHECK(MapRowForward(30, both) == 29u);               // 30 -> 33 -> 29
    CHECK(MapRowForward(5, std::span<const EditLogEntry>{}) == 5u);
}

TEST_CASE("Version discipline: rows below a deletion are applied shifted UP once the edit converged", "[text-highlight][text-worker]")
{
    Env e;
    ManualHighlightExecutor exec;
    FakeHighlightText text(Lines(300, "n = 1"));
    HighlightCache cache(text, e.grammar, e.Services(&exec), WorkerOnly());
    cache.BeginFrame(0, 99);                               // job: rows 0..199
    REQUIRE(exec.Pending() == 1u);
    text.Replace({ text.RowEnd(29), text.RowEnd(32) }, "");   // rows 30..32 deleted: a negative rowDelta
    REQUIRE(text.Rows() == 297u);
    exec.RunNext();
    cache.BeginFrame(0, 49);                               // the next job reaches row 100 at most
    CHECK(cache.Frontier() == 29u);                        // the edited row waits for the frontier work
    CHECK(ReadyRowsMatchFull(cache, text, *e.grammar, 0));
    REQUIRE(exec.Pending() == 1u);
    CHECK(exec.Job(0).startRow == 29u);
    CHECK(exec.Job(0).endRow <= 100u);
    const std::uint64_t fromWorker = cache.Stats().rowsFromWorker;
    exec.RunNext();                                        // re-tokenizes 29, converges at 30 (old 33)
    cache.BeginFrame(0, 49);
    CHECK(cache.Stats().rowsFromWorker - fromWorker <= 2u);   // the second job stopped at convergence...
    CHECK(cache.Frontier() >= 196u);                       // ...so rows past its reach are old 33..199 kept at 30..196
    CHECK(cache.Peek(150) != nullptr);
    CHECK(ReadyRowsMatchFull(cache, text, *e.grammar, 0));
}

TEST_CASE("Version discipline: a held stale block is re-verified after the frontier consumed an edit's checkpoint and moved back", "[text-highlight][text-worker]")
{
    // TE3-17 review I1: the block-first checkpoint in ApplyResult is what keeps J's stale rows 3..7 from
    // turning ready once the frontier walks past row 2 again.
    Env e;
    ManualHighlightExecutor exec;
    FakeHighlightText text(Lines(8, "n = 1"));
    HighlightCache cache(text, e.grammar, e.Services(&exec), WorkerOnly());
    cache.BeginFrame(0, 7);
    REQUIRE(exec.Pending() == 1u);                         // J: every row, from version 0
    CHECK(exec.Job(0).startRow == 0u);
    CHECK(exec.Job(0).endRow == 8u);
    text.Insert(text.RowStart(2), "/*");                   // rows 2.. are now a comment
    SyntaxLimits catchUp = WorkerOnly();
    catchUp.syncCatchUpLines = 1000;                       // budget only: no reset
    const std::uint64_t resets = cache.Stats().resets;
    cache.SetLimits(catchUp);
    REQUIRE(cache.Stats().resets == resets);
    cache.BeginFrame(0, 7);
    for (std::uint32_t row = 0; row < 8; ++row) (void)cache.Line(row);
    REQUIRE(cache.Frontier() > 3u);                        // the UI consumed the edit's first-after checkpoint
    CHECK(ReadyRowsMatchFull(cache, text, *e.grammar, 0));
    text.Insert(text.RowStart(0), " ");                    // an edit above: the frontier moves back to row 0
    exec.RunNext();                                        // J ran on version 0: rows 3..7 in the root state, stale
    cache.SetLimits(WorkerOnly());
    cache.BeginFrame(0, 7);
    CHECK(cache.Stats().resultsApplied == 1u);
    CHECK(ReadyRowsMatchFull(cache, text, *e.grammar, 0));
    for (int i = 0; i < 20 && cache.Frontier() < cache.RowCount(); ++i) { exec.RunAll(); cache.BeginFrame(0, 7); }
    CHECK(cache.Frontier() == cache.RowCount());
    CHECK(ReadyRowsMatchFull(cache, text, *e.grammar, 0));   // rows 3..7 are comment rows, not J's
}

TEST_CASE("Version discipline: a result of an older epoch with the SAME grammar is discarded at apply time", "[text-highlight][text-worker]")
{
    Env e;
    ManualHighlightExecutor exec;
    FakeHighlightText text(Lines(50, "if 1"));
    HighlightCache cache(text, e.grammar, e.Services(&exec), WorkerOnly());
    cache.BeginFrame(0, 49);
    REQUIRE(exec.Pending() == 1u);
    SyntaxLimits l = WorkerOnly();
    l.longLineMaxBytes = 1234;                             // changes what rows hold: Reset, a new epoch
    cache.SetLimits(l);
    exec.RunNext();                                        // the old epoch's job, same grammar snapshot
    cache.BeginFrame(0, 49);
    CHECK(cache.Stats().resultsDiscarded == 1u);
    CHECK(cache.Stats().resultsApplied == 0u);
    CHECK(cache.Frontier() == 0u);
    CHECK(cache.Peek(0) == nullptr);
    REQUIRE(exec.Pending() == 1u);                         // draining the stale result freed the one slot
    CHECK(exec.Job(0).limits.longLineMaxBytes == 1234u);
    exec.RunNext();
    cache.BeginFrame(0, 49);
    CHECK(cache.Stats().resultsApplied == 1u);
    CHECK(cache.Frontier() == cache.RowCount());
    CHECK(ReadyRowsMatchFull(cache, text, *e.grammar, 0));
}

TEST_CASE("Limits: a resumed partial row is handed to the worker with the cache's own limits (carry 596)", "[text-highlight][text-worker]")
{
    Env e;
    std::uint64_t now = 0;
    const std::function<std::uint64_t()> clock = [&now] { return now += 10; };
    ManualHighlightExecutor exec(clock);
    std::string dense;
    for (int i = 0; i < 400; ++i) dense += "if 12 ";
    FakeHighlightText text(Lines(10, "x 1") + "\n" + dense + "\n" + Lines(10, "x 1"));
    SyntaxLimits l = WorkerOnly();
    l.tokenizeLineBudgetUs = 50;
    l.highlightFrameBudgetUs = 200;
    l.longLineMaxBytes = 100000;
    l.regex.matchLimit = 70000;
    l.regex.depthLimit = 3000;
    HighlightCache::Services s = e.Services(&exec);
    s.clock = clock;
    HighlightCache cache(text, e.grammar, s, l);
    const auto sameResultLimits = [](const SyntaxLimits& a, const SyntaxLimits& b) {
        return a.longLineMaxBytes == b.longLineMaxBytes && a.regex.matchLimit == b.regex.matchLimit &&
               a.regex.depthLimit == b.regex.depthLimit;
    };
    bool sawResume = false;
    for (int f = 0; f < 50 && !sawResume; ++f)
    {
        cache.BeginFrame(0, cache.RowCount() - 1);
        REQUIRE(exec.Pending() == 1u);
        if (exec.Job(0).resume) { sawResume = true; break; }
        exec.RunNext();
    }
    REQUIRE(sawResume);
    CHECK(exec.Job(0).startRow == 10u);
    CHECK(exec.Job(0).resume->partial);
    CHECK(sameResultLimits(exec.Job(0).limits, l));        // the limits the partial row was started under
    CHECK(exec.Job(0).limits.tokenizeLineBudgetUs == l.tokenizeLineBudgetUs);

    // A budget-only change keeps the partial row (budgets never change what a row holds): the next
    // resume carries the new budget and the same cap and regex limits.
    const std::uint64_t resets = cache.Stats().resets;
    SyntaxLimits budget = l;
    budget.tokenizeLineBudgetUs = 60;
    cache.SetLimits(budget);
    CHECK(cache.Stats().resets == resets);
    exec.RunNext();
    cache.BeginFrame(0, cache.RowCount() - 1);
    REQUIRE(exec.Pending() == 1u);
    REQUIRE(exec.Job(0).resume.has_value());               // the dense row is still partial: this half is not vacuous
    CHECK(exec.Job(0).startRow == 10u);
    CHECK(sameResultLimits(exec.Job(0).limits, l));
    CHECK(exec.Job(0).limits.tokenizeLineBudgetUs == 60u);

    // A change to what rows hold resets first: no partial row ever crosses into other limits.
    SyntaxLimits cap = budget;
    cap.longLineMaxBytes = 50000;
    cache.SetLimits(cap);
    CHECK(cache.Stats().resets == resets + 1);
    exec.RunNext();                                        // the old epoch's job: discarded
    cache.BeginFrame(0, cache.RowCount() - 1);
    REQUIRE(exec.Pending() == 1u);
    CHECK(exec.Job(0).startRow == 0u);
    CHECK_FALSE(exec.Job(0).resume.has_value());
    CHECK(exec.Job(0).limits.longLineMaxBytes == 50000u);
}

TEST_CASE("Problems: the worker never calls the sink; the cache forwards its reports on the UI thread when it applies the result", "[text-highlight][text-worker]")
{
    ScopeTable scopes;
    const GrammarSnapshot g = CompileTestGrammar(kBadGrammar, scopes);
    MatchScratch ui{ RegexLimits{} };
    ThreadRecordingSink sink;
    ThreadedHighlightExecutor exec;
    FakeHighlightText text(Lines(3, "12") + "\n" + std::string(40, 'a') + "b 34\n" + Lines(3, "56"));
    SyntaxLimits l = WorkerOnly();
    l.regex.matchLimit = 5000;                             // the catastrophic rule hits it on row 3
    HighlightCache::Services s;
    s.uiScratch = &ui;
    s.executor = &exec;
    s.problems = &sink;
    HighlightCache cache(text, g, s, l);
    cache.BeginFrame(0, cache.RowCount() - 1);
    exec.WaitIdle();                                       // the worker ran the job and hit the limit...
    CHECK(sink.hits.empty());                              // ...but reported nothing itself
    cache.BeginFrame(0, cache.RowCount() - 1);             // the UI thread applies the result
    CHECK(cache.Stats().resultsApplied == 1u);
    REQUIRE(sink.hits.size() == 1u);
    CHECK(sink.hits[0] == "Bad#0:match");
    CHECK(sink.threads[0] == std::this_thread::get_id());
    CHECK(cache.Frontier() == cache.RowCount());
}

TEST_CASE("Problems: a discarded result's reports are not forwarded", "[text-highlight][text-worker]")
{
    ScopeTable scopes;
    const GrammarSnapshot g = CompileTestGrammar(kBadGrammar, scopes);
    MatchScratch ui{ RegexLimits{} };
    ThreadRecordingSink sink;
    ManualHighlightExecutor exec;
    FakeHighlightText text(std::string(40, 'a') + "b 34");
    SyntaxLimits l = WorkerOnly();
    l.regex.matchLimit = 5000;
    HighlightCache::Services s;
    s.uiScratch = &ui;
    s.executor = &exec;
    s.problems = &sink;
    HighlightCache cache(text, g, s, l);
    cache.BeginFrame(0, 0);
    l.longLineMaxBytes = 4096;
    cache.SetLimits(l);                                    // a new epoch: the held job's result is stale
    exec.RunNext();
    cache.BeginFrame(0, 0);
    CHECK(cache.Stats().resultsDiscarded == 1u);
    CHECK(sink.hits.empty());
    exec.RunNext();
    cache.BeginFrame(0, 0);
    CHECK(sink.hits.size() == 1u);                         // the current epoch's report arrives
}

TEST_CASE("Problems: a result discarded because the edit log no longer reaches its version reports nothing", "[text-highlight][text-worker]")
{
    ScopeTable scopes;
    const GrammarSnapshot g = CompileTestGrammar(kBadGrammar, scopes);
    MatchScratch ui{ RegexLimits{} };
    ThreadRecordingSink sink;
    ManualHighlightExecutor exec;
    TextBuffer buffer(Rope::FromUtf8(std::string(40, 'a') + "b 34\n12"));
    BufferHighlightText text(buffer);
    SyntaxLimits l = WorkerOnly();
    l.regex.matchLimit = 5000;                             // row 0 hits it
    HighlightCache::Services s;
    s.uiScratch = &ui;
    s.executor = &exec;
    s.problems = &sink;
    HighlightCache cache(text, g, s, l);
    cache.BeginFrame(0, 1);
    REQUIRE(exec.Pending() == 1u);                         // held: it runs on version 0
    SelectionSet sels;
    const std::vector<EditOp> ops{ EditOp{ ByteRange{ 45, 45 }, "1" } };   // row 1 only
    const auto edit = [&](int n) {
        for (int i = 0; i < n; ++i)
        {
            buffer.BeginTransaction(sels);
            buffer.Edit(ops);
            buffer.EndTransaction(sels);
        }
    };
    edit(5000);
    cache.BeginFrame(0, 1);                                // the cache syncs to 5000 (covered)
    const std::uint64_t synced = cache.SyncedVersion();
    const std::uint64_t resets = cache.Stats().resets;
    edit(5000);                                            // TE1 trims at 2 x 4096: version 0 falls out, `synced` stays covered
    REQUIRE_FALSE(buffer.EditLogCovers(0));
    REQUIRE(buffer.EditLogCovers(synced));
    exec.RunNext();
    cache.BeginFrame(0, 1);
    CHECK(cache.Stats().resets == resets);                 // the cache's own sync was covered...
    CHECK(cache.Stats().resultsDiscarded == 1u);           // ...the result's version was not
    CHECK(cache.Stats().resultsApplied == 0u);
    CHECK(sink.hits.empty());                              // a discarded result reports nothing
    REQUIRE(exec.Pending() == 1u);
    exec.RunNext();
    cache.BeginFrame(0, 1);
    CHECK(cache.Stats().resultsApplied == 1u);
    CHECK(sink.hits.size() == 1u);                         // the current result's report arrives
}

TEST_CASE("Urgent: a frame in which Line() refused a visible row makes the next job urgent", "[text-highlight][text-worker]")
{
    Env e;
    ManualHighlightExecutor exec;
    FakeHighlightText text(Lines(1000, "n = 1"));
    HighlightCache cache(text, e.grammar, e.Services(&exec), WorkerOnly());
    cache.BeginFrame(0, 49);
    REQUIRE(exec.Pending() == 1u);
    CHECK_FALSE(exec.Job(0).urgent);
    CHECK(cache.Line(10) == nullptr);                      // refused: the worker owns every row here
    exec.RunNext();
    cache.BeginFrame(200, 249);
    REQUIRE(exec.Pending() == 1u);
    CHECK(exec.Job(0).urgent);                             // the refusal last frame raised it
    exec.RunNext();                                        // no refusal this frame
    cache.BeginFrame(400, 449);
    REQUIRE(exec.Pending() == 1u);
    CHECK_FALSE(exec.Job(0).urgent);
}

TEST_CASE("ManualHighlightExecutor: urgent jobs go first, the newest urgent job first (LIFO among urgent)", "[text-worker]")
{
    ManualHighlightExecutor exec;
    for (const auto& [ticket, urgent] : { std::pair{ 1u, false }, std::pair{ 2u, true }, std::pair{ 3u, false }, std::pair{ 4u, true } })
    {
        HighlightJob j;
        j.ticket = ticket;
        j.urgent = urgent;
        exec.Submit(std::move(j));
    }
    REQUIRE(exec.Pending() == 4u);
    CHECK(exec.Job(0).ticket == 4u);
    CHECK(exec.Job(1).ticket == 2u);
    CHECK(exec.Job(2).ticket == 1u);
    CHECK(exec.Job(3).ticket == 3u);
}

TEST_CASE("ThreadedHighlightExecutor: while a job runs, queued urgent jobs overtake the rest, newest urgent first", "[text-worker]")
{
    ScopeTable scopes;
    const GrammarSnapshot g = CompileTestGrammar(kBlockyGrammar, scopes);
    const Rope rope = Rope::FromUtf8(Lines(20, "if 1"));
    const auto queue = std::make_shared<HighlightResultQueue>();
    const auto makeJob = [&](std::uint64_t ticket, bool urgent) {
        HighlightJob j;
        j.ticket = ticket;
        j.epoch = 1;
        j.snapshot = RopeSnapshot{ rope, 1 };
        j.grammar = g;
        j.states = std::make_shared<StateTable>();
        j.startRow = 0;
        j.endRow = 20;
        j.urgent = urgent;
        j.results = queue;
        return j;
    };
    // A latch clock: the worker's first clock read (inside job 1) blocks until released, so every
    // later Submit lands in the queue while job 1 holds the worker -- the order is deterministic.
    std::mutex m;
    std::condition_variable cv;
    bool started = false;
    bool released = false;
    std::uint64_t now = 0;
    ThreadedHighlightExecutor exec([&] {
        std::unique_lock lock(m);
        if (!started)
        {
            started = true;
            cv.notify_all();
            cv.wait(lock, [&] { return released; });
        }
        return now += 10;
    });
    exec.Submit(makeJob(1, false));
    bool sawStart = false;
    {
        std::unique_lock lock(m);
        sawStart = cv.wait_for(lock, std::chrono::seconds(10), [&] { return started; });
        if (!sawStart) released = true;                    // a late clock read must not block the worker's join
    }
    REQUIRE(sawStart);                                     // never hang the suite if the worker never reads the clock
    exec.Submit(makeJob(2, false));
    exec.Submit(makeJob(3, true));
    exec.Submit(makeJob(4, false));
    exec.Submit(makeJob(5, true));
    CHECK(exec.Pending() == 4u);                           // job 1 is running, not queued
    {
        std::lock_guard lock(m);
        released = true;
    }
    cv.notify_all();
    exec.WaitIdle();
    const std::vector<HighlightResult> results = queue->TakeAll();   // in the order the worker ran them
    REQUIRE(results.size() == 5u);
    CHECK(results[0].ticket == 1u);   // never preempted
    CHECK(results[1].ticket == 5u);   // urgent, newest first
    CHECK(results[2].ticket == 3u);
    CHECK(results[3].ticket == 2u);   // then the rest in submission order
    CHECK(results[4].ticket == 4u);
}
