// TE4-8 (spec s3.2, s5.2): the find bar's worker counts, finds and collects
// against snapshots; a newer job of a kind supersedes the older one; results
// carry their version. The visible matches are recomputed per snapshot,
// never shifted (search matches are not anchors).
#include <catch2/catch_test_macros.hpp>
#include <Arcane/Text/Core/SearchWorker.hpp>
#include <array>
#include <atomic>
#include <chrono>
#include <numeric>
#include <string>
#include <utility>

using namespace Arcane::Text;
using namespace std::chrono_literals;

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
    CompiledQuery Q(std::string text, bool regex = false)
    {
        SearchQuery q; q.text = std::move(text); q.regex = regex; q.caseSensitive = true;
        return TextSearch::Compile(q, "");
    }
    SearchJob Job(SearchJobKind kind, const RopeSnapshot& s, CompiledQuery q)
    {
        SearchJob j;
        j.kind = kind; j.snapshot = s; j.query = std::move(q); j.limits = Lim();
        return j;
    }
    std::optional<SearchJobResult> Settle(SearchWorker& w)
    {
        REQUIRE(w.WaitIdle(5000ms));
        return w.Poll();
    }
}

TEST_CASE("SearchWorker: Count reports the total, the active match's 1-based index and a row histogram", "[text-search]")
{
    SearchWorker worker;
    const RopeSnapshot s{ Rope::FromUtf8(Needles(17)), 42 };
    SearchJob j = Job(SearchJobKind::Count, s, Q("needle"));
    const std::uint64_t third = s.rope.LineStart(2) + 7;         // "line 2 " is 7 bytes
    j.hasCurrent = true;
    j.current = third;
    j.buckets = 4;
    const std::uint64_t ticket = worker.Submit(j);
    const auto r = Settle(worker);
    REQUIRE(r.has_value());
    CHECK(r->ticket == ticket);
    CHECK(r->version == 42);
    CHECK(r->status == SearchStatus::Complete);
    CHECK(r->total == 17);
    CHECK(r->currentIndex == 3);
    REQUIRE(r->bucketCounts.size() == 4);
    CHECK(std::accumulate(r->bucketCounts.begin(), r->bucketCounts.end(), std::uint64_t{ 0 }) == 17);
    CHECK_FALSE(worker.Poll().has_value());
}

TEST_CASE("SearchWorker: a newer job of the same kind supersedes the older one", "[text-search]")
{
    SearchWorker worker;
    const RopeSnapshot s{ Rope::FromUtf8(Needles(2000)), 1 };
    worker.Submit(Job(SearchJobKind::Count, s, Q("needle")));
    const std::uint64_t second = worker.Submit(Job(SearchJobKind::Count, s, Q("line")));
    const auto r = Settle(worker);
    REQUIRE(r.has_value());
    CHECK(r->ticket == second);
    CHECK(r->total == 2000);
    CHECK_FALSE(worker.Poll().has_value());                      // the superseded result never surfaces
}

TEST_CASE("SearchWorker: Find wraps; ReplaceAll collects expanded edits; Cursors collects ranges", "[text-search]")
{
    SearchWorker worker;
    const RopeSnapshot s{ Rope::FromUtf8("k1=v1\nk2=v2"), 9 };
    SearchJob find = Job(SearchJobKind::Find, s, Q("k\\d", true));
    find.from = 7; find.forward = true; find.wrap = true;
    worker.Submit(find);
    auto r = Settle(worker);
    REQUIRE(r.has_value());
    REQUIRE(r->found.has_value());
    CHECK(r->found->begin == 0);                                 // after offset 7 nothing: wrapped to the top
    SearchJob all = Job(SearchJobKind::ReplaceAll, s, Q("(k\\d)=(v\\d)", true));
    all.replacement = "$2=$1";
    all.regexReplacement = true;
    worker.Submit(all);
    r = Settle(worker);
    REQUIRE(r.has_value());
    REQUIRE(r->edits.size() == 2);
    CHECK(r->edits[0].text == "v1=k1");
    CHECK((r->edits[1].range.begin == 6 && r->edits[1].range.end == 11));
    worker.Submit(Job(SearchJobKind::Cursors, s, Q("=")));
    r = Settle(worker);
    REQUIRE(r.has_value());
    CHECK(r->edits.size() == 2);
    CHECK(r->edits[1].text.empty());
}

TEST_CASE("SearchWorker: a multi-line Count also returns the matches touching the requested rows", "[text-search]")
{
    SearchWorker worker;
    const RopeSnapshot s{ Rope::FromUtf8("a\nb\na\nb\na\nb"), 2 };
    SearchJob j = Job(SearchJobKind::Count, s, Q("a\\nb", true));
    j.wantVisible = true;
    j.visibleFirstRow = 2;
    j.visibleLastRow = 3;
    worker.Submit(j);
    const auto r = Settle(worker);
    REQUIRE(r.has_value());
    CHECK(r->total == 3);
    REQUIRE(r->visible.size() == 1);
    CHECK(r->visible[0].begin == 4);
}

TEST_CASE("SearchWorker: a Count top-up recounts only the touched rows and adds them to the old total (D-R4)", "[text-search]")
{
    SearchWorker worker;
    TextBuffer buf(Rope::FromUtf8(Needles(5)), EolMap());        // rows 0..4 "line i needle", row 5 empty
    const RopeSnapshot before = buf.Snapshot();
    SearchJob full = Job(SearchJobKind::Count, before, Q("needle"));
    full.buckets = 2;
    worker.Submit(full);
    const auto base = Settle(worker);
    REQUIRE(base.has_value());
    REQUIRE(base->total == 5);
    CHECK(base->snapshot.version == before.version);              // a result carries the snapshot it ran on

    buf.AppendExternal("line 5 needle\nline 6 needle needle\n");   // TE1's Follow append: old row 5 + new rows 6, 7
    const RopeSnapshot appended = buf.Snapshot();
    SearchJob top = Job(SearchJobKind::Count, appended, Q("needle"));
    top.topUp = true;
    top.base = before;
    top.baseFirstRow = 5; top.baseLastRow = 5;                    // the old last row: the tail joined it
    top.firstRow = 5; top.lastRow = 7;                            // the old last row and the tail, now
    top.baseTotal = base->total;
    top.baseBuckets = base->bucketCounts;
    top.buckets = 2;
    worker.Submit(top);
    auto r = Settle(worker);
    REQUIRE(r.has_value());
    CHECK(r->status == SearchStatus::Complete);
    CHECK(r->total == 8);
    CHECK(r->version == appended.version);
    CHECK(std::accumulate(r->bucketCounts.begin(), r->bucketCounts.end(), std::uint64_t{ 0 }) == 8);

    // An edit that removed matches: the old row's matches are subtracted, the new row's added.
    SelectionSet sels;
    sels.SetSingle(0, 0);
    const Rope& rope = buf.Text();
    const EditOp op{ { rope.LineStart(6), rope.LineEnd(6) }, "gone" };
    buf.BeginTransaction(sels);
    buf.Edit(std::span<const EditOp>(&op, 1));
    buf.EndTransaction(sels);
    SearchJob edited = Job(SearchJobKind::Count, buf.Snapshot(), Q("needle"));
    edited.topUp = true;
    edited.base = appended;
    edited.baseFirstRow = 6; edited.baseLastRow = 6;
    edited.firstRow = 6; edited.lastRow = 6;
    edited.baseTotal = r->total;
    edited.hasCurrent = true;
    edited.current = buf.Text().LineStart(1) + 7;                 // the active match on row 1, above the edit
    edited.baseCurrentIndex = 2;
    worker.Submit(edited);
    r = Settle(worker);
    REQUIRE(r.has_value());
    CHECK(r->total == 6);
    CHECK(r->currentIndex == 2);                                  // above the touched rows: its index stands
}

TEST_CASE("SearchWorker: destroying the worker mid-job cancels and joins", "[text-search]")
{
    const RopeSnapshot s{ Rope::FromUtf8(Needles(200000)), 1 };
    {
        SearchWorker worker;
        worker.Submit(Job(SearchJobKind::Count, s, Q("needle")));
    }   // must not hang
    SUCCEED();
}

// Not in the plan's brief: Cancel makes every in-flight ticket of the kind stale under the lock, so
// whether the job was still pending, running or already finished, its result never surfaces --
// deterministic, no timing assumption. Other kinds are untouched.
TEST_CASE("SearchWorker: Cancel and CancelAll drop the cancelled kinds' results whatever the job's progress", "[text-search]")
{
    SearchWorker worker;
    const RopeSnapshot s{ Rope::FromUtf8(Needles(2000)), 3 };
    worker.Submit(Job(SearchJobKind::Count, s, Q("needle")));
    const std::uint64_t cursors = worker.Submit(Job(SearchJobKind::Cursors, s, Q("needle")));
    worker.Cancel(SearchJobKind::Count);
    auto r = Settle(worker);
    REQUIRE(r.has_value());
    CHECK(r->ticket == cursors);
    CHECK(r->edits.size() == 2000);
    CHECK_FALSE(worker.Poll().has_value());                      // the cancelled Count never surfaces

    worker.Submit(Job(SearchJobKind::Count, s, Q("needle")));
    worker.Submit(Job(SearchJobKind::Find, s, Q("needle")));
    worker.CancelAll();
    REQUIRE(worker.WaitIdle(5000ms));
    CHECK_FALSE(worker.Poll().has_value());
}

// Not in the plan's brief: a stopped scan's status and message pass through the worker and the
// cache unchanged (MatchLimitHit here; EngineError takes the same path), as an error to show.
TEST_CASE("SearchWorker and VisibleMatchCache: a regex limit's status and message surface", "[text-search]")
{
    SearchLimits tight = Lim();
    tight.regex.matchLimit = 1000;
    const RopeSnapshot s{ Rope::FromUtf8("ok\naaaaaaaaaaaaaaaaaaaaaaaaaaaaaab"), 5 };
    SearchWorker worker;
    SearchJob j = Job(SearchJobKind::Count, s, Q("(a+)+$", true));
    j.limits = tight;
    worker.Submit(j);
    const auto r = Settle(worker);
    REQUIRE(r.has_value());
    CHECK(r->status == SearchStatus::MatchLimitHit);
    CHECK(r->message.find("editor.text.regexMatchLimit") != std::string::npos);

    VisibleMatchCache cache;
    (void)cache.Get(s, Q("(a+)+$", true), 1, 0, 1, tight);
    CHECK(cache.Status() == SearchStatus::MatchLimitHit);
    CHECK(cache.Message().find("line 2") != std::string::npos);
}

TEST_CASE("VisibleMatchCache: recomputed per snapshot version, query generation and row window; never shifted", "[text-search]")
{
    VisibleMatchCache cache;
    TextBuffer buf(Rope::FromUtf8("ab ab\nab"), EolMap());
    const CompiledQuery q = Q("ab");
    auto m = cache.Get(buf.Snapshot(), q, 1, 0, 1, Lim());
    CHECK(m.size() == 3);
    CHECK(cache.Recomputes() == 1);
    m = cache.Get(buf.Snapshot(), q, 1, 0, 1, Lim());
    CHECK(cache.Recomputes() == 1);                              // same version, generation, rows: reused
    SelectionSet sels;
    sels.SetSingle(0, 0);
    buf.BeginTransaction(sels);
    const EditOp op{ { 0, 0 }, "x" };
    buf.Edit(std::span<const EditOp>(&op, 1));
    buf.EndTransaction(sels);
    m = cache.Get(buf.Snapshot(), q, 1, 0, 1, Lim());
    CHECK(cache.Recomputes() == 2);                              // a new version: recomputed from the text
    REQUIRE(m.size() == 3);
    CHECK(m[0].begin == 1);
    cache.Get(buf.Snapshot(), q, 2, 0, 1, Lim());
    CHECK(cache.Recomputes() == 3);                              // a new query generation
    cache.Get(buf.Snapshot(), q, 2, 1, 1, Lim());
    CHECK(cache.Recomputes() == 4);                              // scrolled
    cache.Get(buf.Snapshot(), Q("a\\nb", true), 3, 0, 1, Lim());
    CHECK(cache.Status() == SearchStatus::Deferred);             // multi-line: the worker's job
}

// TE4-8 fix round 1 (review I1): a line-path Count runs in row slices and parks between them while a
// Find waits, so F3 during a long count lands first. Deterministic: the slice hook submits the Find
// from the worker thread between the first two slices; no sleeps, no timing.
TEST_CASE("SearchWorker: a Find submitted during a line-path Count completes first; the parked Count resumes to the uninterrupted total", "[text-search]")
{
    const RopeSnapshot s{ Rope::FromUtf8(Needles(500)), 7 };
    SearchJob count = Job(SearchJobKind::Count, s, Q("needle"));
    count.hasCurrent = true;
    count.current = s.rope.LineStart(321) + 9;                   // "line 321 " is 9 bytes
    count.buckets = 8;
    SearchWorker reference;
    reference.Submit(count);
    const auto expected = Settle(reference);
    REQUIRE(expected.has_value());
    REQUIRE(expected->total == 500);
    REQUIRE(expected->currentIndex == 322);

    SearchWorker worker;
    std::atomic<int> slices{ 0 };
    std::uint64_t findTicket = 0;
    SearchJob find = Job(SearchJobKind::Find, s, Q("needle"));
    find.from = 0;
    worker.SetSliceHookForTests(160, [&]
    {
        if (slices.fetch_add(1) == 0) findTicket = worker.Submit(find);
    });
    const std::uint64_t countTicket = worker.Submit(count);
    REQUIRE(worker.WaitIdle(5000ms));
    const auto first = worker.Poll();
    REQUIRE(first.has_value());
    CHECK(first->kind == SearchJobKind::Find);
    CHECK(first->ticket == findTicket);
    REQUIRE(first->found.has_value());
    CHECK(first->found->begin == 7);
    const auto second = worker.Poll();
    REQUIRE(second.has_value());
    CHECK(second->kind == SearchJobKind::Count);
    CHECK(second->ticket == countTicket);                        // the parked Count kept its ticket
    CHECK(second->status == SearchStatus::Complete);
    CHECK(second->total == expected->total);
    CHECK(second->currentIndex == expected->currentIndex);
    CHECK(second->bucketCounts == expected->bucketCounts);
    CHECK(slices.load() > 1);
    CHECK_FALSE(worker.Poll().has_value());
}

// Fix round 1: newest-wins still holds for a parked Count (a newer Count supersedes it), and a
// Cancel drops a parked Count without hanging WaitIdle.
TEST_CASE("SearchWorker: a parked Count is superseded by a newer Count and dropped by Cancel", "[text-search]")
{
    const RopeSnapshot s{ Rope::FromUtf8(Needles(300)), 4 };
    SearchWorker worker;
    std::atomic<int> slices{ 0 };
    std::uint64_t newer = 0;
    worker.SetSliceHookForTests(160, [&]
    {
        if (slices.fetch_add(1) == 0)
        {
            worker.Submit(Job(SearchJobKind::Find, s, Q("needle")));
            newer = worker.Submit(Job(SearchJobKind::Count, s, Q("line")));
        }
    });
    worker.Submit(Job(SearchJobKind::Count, s, Q("needle")));
    REQUIRE(worker.WaitIdle(5000ms));
    auto r = worker.Poll();
    REQUIRE(r.has_value());
    CHECK(r->kind == SearchJobKind::Find);
    r = worker.Poll();
    REQUIRE(r.has_value());
    CHECK(r->ticket == newer);
    CHECK(r->total == 300);
    CHECK_FALSE(worker.Poll().has_value());                      // the superseded Count never surfaces

    slices = 0;
    worker.SetSliceHookForTests(160, [&]
    {
        if (slices.fetch_add(1) == 0)
        {
            worker.Submit(Job(SearchJobKind::Find, s, Q("needle")));
            worker.Cancel(SearchJobKind::Count);
        }
    });
    worker.Submit(Job(SearchJobKind::Count, s, Q("needle")));
    REQUIRE(worker.WaitIdle(5000ms));
    r = worker.Poll();
    REQUIRE(r.has_value());
    CHECK(r->kind == SearchJobKind::Find);
    CHECK_FALSE(worker.Poll().has_value());                      // the cancelled Count never resumes
}

// Fix round 1 (minor 1): a multi-line match ending exactly at the first visible row's start does not
// touch the visible rows; one beginning inside them does.
TEST_CASE("SearchWorker: a multi-line match ending exactly at the visible rows' start is not visible", "[text-search]")
{
    SearchWorker worker;
    const RopeSnapshot s{ Rope::FromUtf8("a\nb\na\nb"), 5 };
    SearchJob j = Job(SearchJobKind::Count, s, Q("a\n", true));
    j.wantVisible = true;
    j.visibleFirstRow = 1;                                       // row 1 starts at 2, where "a\n" at [0, 2) ends
    j.visibleLastRow = 2;
    worker.Submit(j);
    const auto r = Settle(worker);
    REQUIRE(r.has_value());
    CHECK(r->total == 2);
    REQUIRE(r->visible.size() == 1);
    CHECK(r->visible[0].begin == 4);
}

// Fix round 1 (minor 3): a top-up for a multi-line or a scoped query falls back to a full Count.
TEST_CASE("SearchWorker: a Count top-up for a multi-line or scoped query runs as a full Count", "[text-search]")
{
    SearchWorker worker;
    const RopeSnapshot s{ Rope::FromUtf8("a\nb\na\nb\na\nb"), 6 };
    SearchJob j = Job(SearchJobKind::Count, s, Q("a\nb", true));
    j.topUp = true;
    j.base = s;
    j.baseTotal = 999;
    j.firstRow = j.lastRow = 0;
    worker.Submit(j);
    auto r = Settle(worker);
    REQUIRE(r.has_value());
    CHECK(r->total == 3);

    SearchQuery q; q.text = "a"; q.caseSensitive = true; q.scope = { ByteRange{ 0, 5 } };
    SearchJob scoped = Job(SearchJobKind::Count, s, TextSearch::Compile(q, ""));
    scoped.topUp = true;
    scoped.base = s;
    scoped.baseTotal = 999;
    scoped.firstRow = scoped.lastRow = 0;
    worker.Submit(scoped);
    r = Settle(worker);
    REQUIRE(r.has_value());
    CHECK(r->total == 2);                                        // "a" at 0 and 4 inside [0, 5)
}

// Fix round 2: a slice ends at the first row boundary at or past the byte budget. Twelve 10-byte rows (the last 9, no break):
// a 25-byte budget takes 3 rows (30 bytes) per slice, 30 bytes also 3 (exactly at the boundary), 31
// bytes 4 -- the hook runs between slices, so slices - 1 times.
TEST_CASE("SearchWorker: a Count slice ends at the first row boundary at or past the byte budget", "[text-search]")
{
    std::string text;
    for (int i = 0; i < 12; ++i) text += "abcneedle\n";             // 10 bytes per row
    text.pop_back();                                               // no trailing empty 13th row
    const RopeSnapshot s{ Rope::FromUtf8(text), 3 };
    const std::array<std::pair<std::uint64_t, int>, 4> cases{ { { 25, 3 }, { 30, 3 }, { 31, 2 }, { 1u << 20, 0 } } };
    for (const auto& [budget, between] : cases)
    {
        SearchWorker worker;
        std::atomic<int> slices{ 0 };
        worker.SetSliceHookForTests(budget, [&] { slices.fetch_add(1); });
        worker.Submit(Job(SearchJobKind::Count, s, Q("needle")));
        const auto r = Settle(worker);
        INFO("budget " << budget);
        REQUIRE(r.has_value());
        CHECK(r->status == SearchStatus::Complete);
        CHECK(r->total == 12);
        CHECK(slices.load() == between);
    }
}

// Fix round 2: rows longer than the budget still slice (one row per slice), so a long-line file
// cannot hold a pending Find behind the whole Count; the sliced total, active index and histogram
// equal an uninterrupted count's.
TEST_CASE("SearchWorker: a long-line document slices one row at a time and counts the same", "[text-search]")
{
    std::string text;
    for (int row = 0; row < 6; ++row)
    {
        for (int k = 0; k < 20; ++k) text += "xxxxxxxxxx needle ";       // 360 bytes, 20 matches per row
        if (row < 5) text += '\n';                                // 6 rows, no trailing empty row
    }
    const RopeSnapshot s{ Rope::FromUtf8(text), 9 };
    SearchJob count = Job(SearchJobKind::Count, s, Q("needle"));
    count.hasCurrent = true;
    count.current = s.rope.LineStart(4) + 11;                  // row 4's first match: index 4 * 20 + 1
    count.buckets = 3;

    SearchWorker reference;
    std::atomic<int> referenceSlices{ 0 };
    reference.SetSliceHookForTests(std::uint64_t(1) << 40, [&] { referenceSlices.fetch_add(1); });
    reference.Submit(count);
    const auto expected = Settle(reference);
    REQUIRE(expected.has_value());
    CHECK(referenceSlices.load() == 0);                        // uninterrupted: one slice
    REQUIRE(expected->total == 120);
    REQUIRE(expected->currentIndex == 81);

    SearchWorker worker;
    std::atomic<int> slices{ 0 };
    std::uint64_t findTicket = 0;
    SearchJob find = Job(SearchJobKind::Find, s, Q("needle"));
    worker.SetSliceHookForTests(64, [&]                        // every row (361 bytes) exceeds the budget
    {
        if (slices.fetch_add(1) == 0) findTicket = worker.Submit(find);
    });
    const std::uint64_t countTicket = worker.Submit(count);
    REQUIRE(worker.WaitIdle(5000ms));
    const auto first = worker.Poll();
    REQUIRE(first.has_value());
    CHECK(first->kind == SearchJobKind::Find);                 // landed after the first one-row slice
    CHECK(first->ticket == findTicket);
    const auto second = worker.Poll();
    REQUIRE(second.has_value());
    CHECK(second->ticket == countTicket);
    CHECK(second->status == SearchStatus::Complete);
    CHECK(second->total == expected->total);
    CHECK(second->currentIndex == expected->currentIndex);
    CHECK(second->bucketCounts == expected->bucketCounts);
    CHECK(slices.load() == 5);                                 // 6 rows, 6 slices, 5 gaps
}

// Fix round 2b: a job whose limits carry countSliceBytes = 0 (nothing mapped the setting yet) slices at
// kDefaultCountSliceBytes, not one row at a time: a document under 1 MiB counts in one slice.
TEST_CASE("SearchWorker: countSliceBytes 0 falls back to the setting's default", "[text-search]")
{
    const RopeSnapshot s{ Rope::FromUtf8(Needles(500)), 6 };     // ~8 KB, well under 1 MiB
    CHECK(SearchLimits{}.countSliceBytes == kDefaultCountSliceBytes);   // the struct's own default
    SearchJob count = Job(SearchJobKind::Count, s, Q("needle"));
    count.limits.countSliceBytes = 0;                                 // a caller that zeroed it
    REQUIRE(s.rope.Size() < kDefaultCountSliceBytes);

    SearchWorker reference;
    reference.SetSliceHookForTests(std::uint64_t(1) << 40, {});
    reference.Submit(count);
    const auto expected = Settle(reference);
    REQUIRE(expected.has_value());

    SearchWorker worker;
    std::atomic<int> slices{ 0 };
    worker.SetSliceHookForTests(0, [&] { slices.fetch_add(1); });   // 0 = the job's limits -> the default
    worker.Submit(count);
    const auto r = Settle(worker);
    REQUIRE(r.has_value());
    CHECK(r->status == SearchStatus::Complete);
    CHECK(r->total == expected->total);
    CHECK(r->total == 500);
    CHECK(slices.load() == 0);                                     // one slice
}
