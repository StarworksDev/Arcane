#include <catch2/catch_test_macros.hpp>
#include <rapidcheck.h>
#include <rapidcheck/catch.h>

#include "Helpers/TextGrammarFixtures.hpp"
#include "Helpers/TextHighlightFixtures.hpp"
#include <Arcane/Text/Syntax/HighlightCache.hpp>
#include <Arcane/Text/Syntax/HighlightWorker.hpp>

#include <algorithm>
#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

using namespace Arcane::Text;
using namespace Arcane::Test;

namespace
{
    // Blocky plus a catastrophic FIRST rule. Under a match limit of 2000, (a+)+$ hits the limit on a run of 18 a's
    // that is not at the end of the line (the rule is then disabled for the rest of that line, s4.2), and matches
    // where a line ends in a's.
    std::string WithCatastrophicRule(std::string_view grammar)
    {
        constexpr std::string_view patterns = "\"patterns\":[";
        std::string g(grammar);
        g.insert(g.find(patterns) + patterns.size(), R"({"match":"(a+)+$","scope":"invalid.catastrophic.blocky"},)");
        return g;
    }

    // rapidcheck's inRange and element scale their RANGE with the test's size (size 0 always picks the first
    // element / the minimum), so over 100 tests about half of the budgets, step kinds and edit positions would
    // come from a shrunken range. Every choice below is drawn from its whole range at every size; only the
    // text's length (the container) still grows with size. Shrinking is unchanged.
    template <typename T>
    T Any(rc::Gen<T> gen)
    {
        return *rc::gen::resize(rc::kNominalSize, std::move(gen));
    }

    // 20 tokenizer steps in 20 bytes: under a 1 us line budget a row holding it stops partial at the 16-step
    // stride even when the 24-byte cap cuts the row. Without it (and Any() above) partial rows were too rare for
    // the D-R3 mutations to be found in 100 tests (TE3-17 report, mutation evidence).
    const std::string& Dense()
    {
        static const std::string d = "{}{}{}{}{}{}{}{}{}{}";
        return d;
    }

    const std::vector<std::string>& Pieces()
    {
        static const std::vector<std::string> p = { "a", "if ", "12", "\"", "\\\"", "/*", "*/", "//", " ", "\n", "\n",
                                                    "{", "}", "fn x", "else", "\"k\": ", std::string(30, 'q'),
                                                    "1 2 3 4 5 6 7 8 ",           // 8 steps: lines often pass the 16-step budget stride
                                                    std::string(18, 'a'), "b",     // the catastrophic rule's food
                                                    Dense(),
                                                    // the whole shape the match limit decides: 18 a's (limit hit under 2000, so the
                                                    // rule is off for the rest of the line) and a line that ENDS in a's (matched
                                                    // only while the rule is on)
                                                    std::string(18, 'a') + "b a\n" };
        return p;
    }

    std::string RandomText(std::size_t maxPieces)
    {
        const auto picks = *rc::gen::container<std::vector<std::size_t>>(
            rc::gen::resize(rc::kNominalSize, rc::gen::inRange<std::size_t>(0, Pieces().size())));   // every piece at every size
        std::string s;
        for (std::size_t i = 0; i < picks.size() && i < maxPieces; ++i) s += Pieces()[picks[i]];
        return s;
    }

    // One random edit anywhere in the text (the brief's case 0).
    void RandomEdit(FakeHighlightText& text)
    {
        const std::string current = text.Text();
        const std::size_t a = Any(rc::gen::inRange<std::size_t>(0, current.size() + 1));
        const std::size_t b = std::min(current.size(), a + Any(rc::gen::inRange<std::size_t>(0, 12)));
        text.Replace({ a, b }, RandomText(4));
    }

    // One edit that starts on `row` (somewhere inside it) and removes up to 12 bytes from there.
    void EditOnRow(FakeHighlightText& text, std::uint32_t row)
    {
        const ByteOffset size = text.Text().size();
        const ByteOffset rowStart = text.RowStart(row);
        const ByteOffset a = rowStart + Any(rc::gen::inRange<ByteOffset>(0, text.RowEnd(row) - rowStart + 1));
        const ByteOffset b = std::min(size, a + Any(rc::gen::inRange<ByteOffset>(0, 12)));
        text.Replace({ a, b }, RandomText(4));
    }
}

TEST_CASE("Highlight property: after random edits, held/stale worker slices and partial catch-up, every row equals a full re-tokenize",
          "[text-highlight][property]")
{
    rc::prop("incremental == full", [] {
        ScopeTable scopes;
        const bool catastrophic = *rc::gen::arbitrary<bool>();
        const std::string source = catastrophic ? WithCatastrophicRule(kBlockyGrammar) : std::string(kBlockyGrammar);
        const GrammarSnapshot g = CompileTestGrammar(source, scopes);

        // One fake clock for the UI catch-up, the per-line budget and the worker's frame budget.
        std::uint64_t now = 0;
        const std::uint64_t tick = Any(rc::gen::inRange<std::uint64_t>(1, 21));   // us per clock read
        const std::function<std::uint64_t()> clock = [&now, tick] { return now += tick; };

        MatchScratch ui{ RegexLimits{} };   // the cache applies its own regex limits before every UI tokenize
        ManualHighlightExecutor exec(clock);
        FakeHighlightText text(RandomText(120));
        SyntaxLimits l;
        l.longLineMaxBytes = Any(rc::gen::element(0u, 24u, 4096u));   // 24: many lines exceed it -- the cap and root resync under test
        l.syncCatchUpLines = Any(rc::gen::inRange<std::uint32_t>(0, 6));
        l.tokenizeLineBudgetUs = Any(rc::gen::element(0u, 1u, 15u, 60u, 400u));    // 1: every 16th step stops a line
        l.highlightFrameBudgetUs = Any(rc::gen::element(0u, 1u, 40u, 300u));       // 1: one row, or one slice of one, per job
        l.syncCatchUpBudgetUs = Any(rc::gen::element(0u, 1u, 100u));
        l.regex.matchLimit = catastrophic ? 2000u : 0u;
        HighlightCache::Services s;
        s.uiScratch = &ui;
        s.executor = &exec;
        s.clock = clock;
        HighlightCache cache(text, g, s, l);

        const int steps = Any(rc::gen::inRange(1, 30));
        for (int step = 0; step < steps; ++step)
        {
            switch (Any(rc::gen::inRange(0, 10)))
            {
                case 0:   // an edit
                    RandomEdit(text);
                    break;
                case 1:   // a frame, drawing a random visible window
                {
                    const std::uint32_t rows = text.Rows();
                    const std::uint32_t first = Any(rc::gen::inRange<std::uint32_t>(0, rows));
                    const std::uint32_t last = std::min(rows - 1, first + Any(rc::gen::inRange<std::uint32_t>(0, 10)));
                    cache.BeginFrame(first, last);
                    for (std::uint32_t r = first; r <= last; ++r) (void)cache.Line(r);
                    break;
                }
                case 2:   // the held worker runs (possibly on a stale version)
                    exec.RunNext();
                    break;
                case 3:   // a frame without drawing
                    cache.BeginFrame(0, 0);
                    break;
                case 4:   // a live settings change: budgets (never a reset) and, with the catastrophic rule, the match limit (a reset)
                    l.tokenizeLineBudgetUs = Any(rc::gen::element(0u, 1u, 15u, 60u, 400u));
                    l.highlightFrameBudgetUs = Any(rc::gen::element(0u, 1u, 40u, 300u));
                    if (catastrophic) l.regex.matchLimit = Any(rc::gen::element(2000u, 0u));   // 0 = PCRE2's default
                    cache.SetLimits(l);
                    break;
                case 5:   // carry 659: several edits before the next frame, so ONE Sync applies them all, in order
                {
                    const int edits = Any(rc::gen::inRange(2, 6));
                    for (int e = 0; e < edits; ++e) RandomEdit(text);
                    break;
                }
                case 6:   // carry 659: an edit near the frontier while it is mid-buffer (above, at, or below it)
                {
                    cache.BeginFrame(0, 0);   // synced: the frontier is in the current text's rows
                    const auto rows = static_cast<std::int64_t>(text.Rows());
                    const auto near = static_cast<std::int64_t>(cache.Frontier()) + Any(rc::gen::inRange<std::int64_t>(-2, 4));
                    EditOnRow(text, static_cast<std::uint32_t>(std::clamp<std::int64_t>(near, 0, rows - 1)));
                    break;
                }
                case 7:   // carry 659: a row left partial at the frontier, an edit BELOW it (the row survives), then resumed
                {
                    cache.BeginFrame(0, 0);
                    const std::uint32_t f = cache.Frontier();
                    if (f >= text.Rows()) break;        // all ready: no frontier row
                    text.Insert(text.RowStart(f), Dense() + "\n");   // row f: past the 16-step stride; the old row f moves down
                    SyntaxLimits tight = l;
                    tight.tokenizeLineBudgetUs = 1;     // budget only: no reset; row f stops partial at the stride
                    tight.highlightFrameBudgetUs = 1;
                    cache.SetLimits(tight);
                    cache.BeginFrame(f, f);             // synced: the insert put the frontier at f
                    if (l.syncCatchUpLines > 0 && *rc::gen::arbitrary<bool>())
                    {
                        (void)cache.Line(f);            // the UI's Step leaves row f partial
                    }
                    else
                    {
                        exec.RunAll();                  // any stale job first, so the next one starts at f under `tight`
                        cache.BeginFrame(f, f);
                        exec.RunNext();                 // the worker's slice ends partial at row f
                    }
                    cache.BeginFrame(f, f);             // the worker's partial row (if any) is applied
                    EditOnRow(text, Any(rc::gen::inRange<std::uint32_t>(f + 1, text.Rows())));   // elsewhere: row f is untouched
                    if (*rc::gen::arbitrary<bool>()) RandomEdit(text);                      // sometimes another edit anywhere
                    cache.SetLimits(l);
                    cache.BeginFrame(f, std::min(text.Rows() - 1, f + 4));   // Sync maps the edits; f keeps its checkpoint
                    if (l.syncCatchUpLines > 0 && *rc::gen::arbitrary<bool>())
                    {
                        (void)cache.Line(f);            // resumed by the UI's Step
                    }
                    else
                    {
                        exec.RunAll();                  // a held job (resuming f over the edit, mapped forward at apply)
                        cache.BeginFrame(f, std::min(text.Rows() - 1, f + 4));
                        exec.RunNext();                 // then a fresh job resuming f via job.resume
                    }
                    break;
                }
                case 8:   // a trimmed log (TE1 trims at 2x4096 batches; the fake models it directly): the next Sync resets,
                          // and every in-flight worker result from before it is discarded at apply
                    text.ForgetLog();
                    break;
                case 9:   // TE3-17 review I1: a held stale block applied after the frontier consumed an edit's first-after
                {         // checkpoint and a later edit above moved it back -- the block's first row must be re-verified
                    SyntaxLimits whole = l;
                    whole.highlightFrameBudgetUs = 0;   // budget only (no reset): job J covers the whole buffer
                    whole.tokenizeLineBudgetUs = 0;
                    cache.SetLimits(whole);
                    for (int i = 0; i < 64; ++i)       // nothing in flight, so the frame below submits J
                    {
                        exec.RunAll();
                        cache.BeginFrame(0, 0);
                        if (exec.Pending() == 0) break;
                    }
                    if (exec.Pending() != 0) { cache.SetLimits(l); break; }
                    if (text.Rows() < 3) text.Append("\n\n");
                    text.ForgetLog();
                    cache.BeginFrame(0, text.Rows() - 1);   // the gap resets the cache; J is held over every row (no Line())
                    const std::uint32_t r = Any(rc::gen::inRange<std::uint32_t>(1, text.Rows()));
                    text.Insert(text.RowStart(r), Any(rc::gen::element<std::string>("\"", "/*")));   // rows below r change state
                    whole.syncCatchUpLines = 1u << 20;   // budget only: the UI catches up past r + 1
                    whole.syncCatchUpBudgetUs = 0;
                    cache.SetLimits(whole);
                    for (int i = 0; i < 64 && cache.Frontier() <= r + 1; ++i)
                    {
                        cache.BeginFrame(0, text.Rows() - 1);
                        for (std::uint32_t row = 0; row < text.Rows(); ++row) (void)cache.Line(row);
                    }
                    text.Insert(text.RowStart(0), " ");   // a neutral edit above: the frontier moves back to row 0
                    exec.RunNext();                         // J, from before both edits
                    cache.SetLimits(l);
                    cache.BeginFrame(0, 0);                 // J's rows are applied, mapped forward
                    break;
                }
            }
            if (cache.SyncedVersion() == text.Version())   // comparable only once the cache has seen the edits
                RC_ASSERT(ReadyRowsMatchFull(cache, text, *g, l.longLineMaxBytes, l.regex));   // never stale, never partial
        }

        // Drive to completion and compare every row -- the rows that were partial along the way included.
        // A 1 us budget moves a job one slice at a time, so the bound scales with the text: every round
        // finishes at least a slice, twice over for slack. The frame comes BEFORE the
        // frontier test: if the last step was an edit, only BeginFrame's Sync shows it (a cache that was complete
        // before that edit still reports Frontier() == RowCount() until then).
        const std::size_t driveRounds = 2 * (text.Text().size() + text.Rows()) + 16;
        for (std::size_t i = 0; i < driveRounds; ++i)
        {
            cache.BeginFrame(0, text.Rows() - 1);
            if (cache.Frontier() == cache.RowCount()) break;
            exec.RunAll();
        }
        RC_ASSERT(cache.SyncedVersion() == text.Version());
        RC_ASSERT(cache.Frontier() == cache.RowCount());
        const auto full = FullTokenize(text.Snapshot().rope, *g, l.longLineMaxBytes, l.regex);
        for (std::uint32_t r = 0; r < cache.RowCount(); ++r)
        {
            const LineTokens* t = cache.Peek(r);
            RC_ASSERT(t != nullptr);
            RC_ASSERT(!t->partial);
            RC_ASSERT(RunsEqual(*t, full[r]));
        }
    });
}
