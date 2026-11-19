#include <Arcane/Text/Core/SearchWorker.hpp>

#include <Arcane/Base/ServiceThread.hpp>         // the engine's dedicated-thread wrapper (ArcaneCore)
#include <Arcane/Text/Core/SearchCommands.hpp>   // ExpandReplacement

#include <Arcane/Core/Constant.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <deque>
#include <functional>
#include <initializer_list>
#include <mutex>

namespace Arcane::Text
{
    namespace
    {
        // The bytes of rows [first, last] (clamped) as a ForEachMatch window: every match BEGINNING on them.
        ByteRange RowsWindow(const Rope& rope, std::uint32_t first, std::uint32_t last)
        {
            const std::uint32_t lastRow = std::min(last, rope.LineCount() - 1);
            if (first > lastRow) return { 0, 0 };
            return { rope.LineStart(first), rope.LineEnd(lastRow) + 1 };
        }

        // The last row of the slice starting at `first`: the first row boundary at or past `sliceBytes`
        // bytes (the row's line break included), never past `lastRow`, and always at least one row -- so a row
        // longer than the budget is a slice of its own (TE4-8 fix round 2: a byte budget, not a row
        // count, bounds how long a pending Find waits behind a Count on long-line files). 0 = the
        // setting's default (kDefaultCountSliceBytes): limits nobody filled in never degrade to row slices.
        std::uint32_t SliceLastRow(const Rope& rope, std::uint32_t first, std::uint32_t lastRow, std::uint64_t sliceBytes)
        {
            if (sliceBytes == 0) sliceBytes = kDefaultCountSliceBytes;
            const ByteOffset start = rope.LineStart(first);
            if (sliceBytes >= rope.Size() - start) return lastRow;                 // the rest fits (no overflow)
            return std::clamp(rope.OffsetToPoint(start + sliceBytes - 1).row, first, lastRow);   // the budget's last byte's row
        }

        // A line-path Count's progress, carried across slices: when a higher-priority job is pending
        // the Count parks itself (same ticket) and resumes here after it.
        struct CountProgress
        {
            bool started = false;
            std::uint8_t phase = 0;            // top-up: 0 = the base's touched rows, 1 = the touched rows now
            std::uint32_t nextRow = 0;         // the next row to scan in this phase
            std::uint64_t dropped = 0, added = 0;
            SearchJobResult out;               // total, currentIndex, bucketCounts, visible so far
        };

        // A top-up only for the line path over the whole document; anything else runs as a full Count.
        bool IsTopUp(const SearchJob& job)
        {
            return job.topUp && !job.query.multiline && job.query.scope.empty();
        }

        // Scans rows [p.nextRow, last] of `snap` slice by slice. False = parked (yield() asked for it);
        // true = done, or stopped with p.out.status != Complete.
        bool ScanRows(const RopeSnapshot& snap, std::uint32_t last, const SearchJob& job, const std::atomic<bool>& cancel,
                      CountProgress& p, std::uint64_t sliceBytes, const std::function<bool()>& yield, const SearchHitFn& onHit)
        {
            const std::uint32_t lastRow = std::min(last, snap.rope.LineCount() - 1);
            while (p.nextRow <= lastRow)
            {
                const std::uint32_t sliceLast = SliceLastRow(snap.rope, p.nextRow, lastRow, sliceBytes);
                p.out.status = TextSearch::ForEachMatch(snap, job.query, RowsWindow(snap.rope, p.nextRow, sliceLast), job.limits, &cancel,
                                                        onHit, &p.out.message);
                if (p.out.status != SearchStatus::Complete) return true;
                p.nextRow = sliceLast + 1;
                if (sliceLast == lastRow) break;
                if (yield()) return false;
            }
            return true;
        }

        // D-R4's top-up: the base total, minus the base's matches on the touched base rows, plus the
        // matches on the touched rows now; the histogram and the active index adjusted the same way.
        // Across chained top-ups the histogram's placement drifts (the base buckets were scaled for the
        // base's row count; visual only, the sum is exact) until the next full count. False = parked.
        bool RunTopUp(const SearchJob& job, const std::atomic<bool>& cancel, CountProgress& p, std::uint64_t sliceBytes,
                      const std::function<bool()>& yield)
        {
            SearchJobResult& out = p.out;
            if (!p.started)
            {
                p.started = true;
                out.bucketCounts = job.baseBuckets;
                p.nextRow = job.baseFirstRow;
            }
            const auto buckets = static_cast<std::uint64_t>(out.bucketCounts.size());
            const std::uint64_t baseLines = job.base.rope.LineCount(), lines = job.snapshot.rope.LineCount();
            const auto fail = [&]
            {
                // A stopped top-up keeps a coherent total (the matches counted so far) and no half-adjusted histogram.
                out.total = job.baseTotal - std::min(job.baseTotal, p.dropped) + p.added;
                out.currentIndex = 0;
                out.bucketCounts.clear();
                return true;
            };
            if (p.phase == 0)
            {
                if (!ScanRows(job.base, job.baseLastRow, job, cancel, p, sliceBytes, yield, [&](const SearchHit& h)
                {
                    ++p.dropped;
                    if (buckets > 0)
                        if (std::uint32_t& b = out.bucketCounts[static_cast<std::size_t>(std::uint64_t{ h.row } * buckets / baseLines)]; b > 0) --b;
                    return true;
                }))
                    return false;
                if (out.status != SearchStatus::Complete) return fail();
                p.phase = 1;
                p.nextRow = job.firstRow;
                if (yield()) return false;
            }
            if (!ScanRows(job.snapshot, job.lastRow, job, cancel, p, sliceBytes, yield, [&](const SearchHit& h)
            {
                ++p.added;
                if (buckets > 0) ++out.bucketCounts[static_cast<std::size_t>(std::uint64_t{ h.row } * buckets / lines)];
                return true;
            }))
                return false;
            if (out.status != SearchStatus::Complete) return fail();
            out.total = job.baseTotal - std::min(job.baseTotal, p.dropped) + p.added;
            const ByteRange now = RowsWindow(job.snapshot.rope, job.firstRow, job.lastRow);
            if (job.hasCurrent && job.baseCurrentIndex > 0)
            {
                if (now.end <= now.begin || job.current < now.begin)
                    out.currentIndex = job.baseCurrentIndex;                                  // above the edit: same matches before it
                else if (job.current >= now.end && job.baseCurrentIndex > p.dropped)
                    out.currentIndex = job.baseCurrentIndex - p.dropped + p.added;            // below it: shifted by the change
            }                                                                                 // inside it: unknown (0)
            return true;
        }

        // A match touches the visible rows when it overlaps them, or is empty at their start; one that
        // ends exactly at their start does not.
        bool TouchesVisible(const ByteRange& m, const ByteRange& vis)
        {
            return (m.begin >= vis.begin || m.end > vis.begin) && m.begin < vis.end;
        }

        // A full Count. The line path runs in byte-budget slices of whole rows (false = parked); a multi-line Count stays one
        // unsliced pass (bounded by multilineMaxBytes: the materialized path refuses anything larger).
        bool RunCount(const SearchJob& job, const std::atomic<bool>& cancel, CountProgress& p, std::uint64_t sliceBytes,
                      const std::function<bool()>& yield)
        {
            const Rope& rope = job.snapshot.rope;
            const std::uint32_t lines = rope.LineCount();
            SearchJobResult& out = p.out;
            if (!p.started)
            {
                p.started = true;
                if (job.buckets > 0) out.bucketCounts.assign(job.buckets, 0);
            }
            ByteRange visible{};
            if (job.wantVisible)
            {
                const std::uint32_t last = std::min(job.visibleLastRow, lines - 1);
                visible = { rope.LineStart(std::min(job.visibleFirstRow, last)), rope.LineEnd(last) + 1 };
            }
            const SearchHitFn onHit = [&](const SearchHit& h)
            {
                ++out.total;
                if (job.hasCurrent && h.range.begin == job.current) out.currentIndex = out.total;
                if (job.buckets > 0)
                    ++out.bucketCounts[static_cast<std::size_t>(static_cast<std::uint64_t>(h.row) * job.buckets / lines)];
                if (job.wantVisible && TouchesVisible(h.range, visible)) out.visible.push_back(h.range);
                return true;
            };
            if (!job.query.multiline) return ScanRows(job.snapshot, lines - 1, job, cancel, p, sliceBytes, yield, onHit);
            out.status = TextSearch::ForEachMatch(job.snapshot, job.query, ByteRange{ 0, rope.Size() + 1 }, job.limits, &cancel, onHit,
                                                  &out.message);
            return true;
        }

        // Runs `job` into `out`; a Count resumes from and records into `p`. False = a sliced Count parked
        // itself for a higher-priority job (`p` holds its progress); true = `out` is final.
        bool RunSearchJob(const SearchJob& job, std::uint64_t ticket, const std::atomic<bool>& cancel, CountProgress& p,
                          std::uint64_t sliceBytes, const std::function<bool()>& yield, SearchJobResult& out)
        {
            if (!job.query.Valid())
            {
                out.status = job.query.error.empty() ? SearchStatus::EmptyQuery : SearchStatus::InvalidPattern;
                out.message = job.query.error;
            }
            else
            {
                const ByteRange all{ 0, job.snapshot.rope.Size() + 1 };
                switch (job.kind)
                {
                case SearchJobKind::Count:
                    if (!(IsTopUp(job) ? RunTopUp(job, cancel, p, sliceBytes, yield) : RunCount(job, cancel, p, sliceBytes, yield)))
                        return false;
                    out = std::move(p.out);
                    break;
                case SearchJobKind::Find:
                    out.found = TextSearch::FindNext(job.snapshot, job.query, job.from, job.forward, job.wrap, job.limits, &out.status,
                                                     &cancel, &out.message, job.notEmptyAtFrom);
                    break;
                case SearchJobKind::ReplaceAll:
                case SearchJobKind::Cursors:
                    out.status = TextSearch::ForEachMatch(job.snapshot, job.query, all, job.limits, &cancel, [&](const SearchHit& h)
                    {
                        out.edits.push_back(EditOp{ h.range, job.kind == SearchJobKind::ReplaceAll
                                                             ? ExpandReplacement(job.replacement, h, job.regexReplacement)
                                                             : std::string{} });
                        return true;
                    }, &out.message);
                    break;
                }
            }
            out.kind = job.kind;
            out.ticket = ticket;
            out.version = job.snapshot.version;
            out.snapshot = job.snapshot;
            return true;
        }
    }

    struct SearchWorker::Impl
    {
        ARC_CONSTANT("one pending/running/latest slot per SearchJobKind, derived from the enum's last value")
        static constexpr std::size_t kKinds = static_cast<std::size_t>(SearchJobKind::Count) + 1;   // one slot per kind
        // A Count parked between slices keeps its ticket and its progress in its pending slot.
        struct Pending { std::uint64_t ticket = 0; SearchJob job; CountProgress progress; };
        std::mutex mutex;
        std::condition_variable wake, idle;
        std::array<std::optional<Pending>, kKinds> pending;
        std::array<std::shared_ptr<std::atomic<bool>>, kKinds> running;
        std::array<std::uint64_t, kKinds> latest{};
        std::deque<SearchJobResult> results;
        std::uint64_t nextTicket = 1;
        bool busy = false;
        bool stop = false;                               // set by the ServiceThread's wake callback, under `mutex`
        std::uint64_t sliceBytesForTests = 0;            // SetSliceHookForTests; 0 = the job's limits.countSliceBytes (0 there = the default)
        std::function<void()> betweenSlices;             // tests only
        // docs/onboarding.md: no ad-hoc std::thread. A count of a 400 MB log runs for seconds, so it
        // must not occupy a JobSystem worker (ServiceThread.hpp: JobSystem workers never block); the
        // engine's dedicated-thread wrapper owns the thread's name, stop flag, join and the crash
        // window's stack guarantee, and this Impl keeps its own queue (ServiceThread's documented shape).
        std::unique_ptr<Arcane::ServiceThread> thread;

        bool AnyPending() const { return std::any_of(pending.begin(), pending.end(), [](const auto& p) { return p.has_value(); }); }

        // Between Count slices (no lock held): park when a Find / Replace All / Cursors job waits or the
        // worker stops. Not a second thread per document; and a parked Count resumes where it stopped,
        // so repeated F3 never restarts (or starves) it.
        bool ShouldYield(const std::function<void()>& hook)
        {
            if (hook) hook();
            std::lock_guard lock(mutex);
            return stop || std::any_of(pending.begin(), pending.begin() + static_cast<std::ptrdiff_t>(SearchJobKind::Count),
                                       [](const auto& p) { return p.has_value(); });
        }

        void Run()
        {
            std::unique_lock lock(mutex);
            for (;;)
            {
                wake.wait(lock, [&] { return stop || AnyPending(); });
                if (stop) return;
                std::size_t kind = 0;
                while (!pending[kind]) ++kind;                       // Find, ReplaceAll, Cursors, Count
                Pending job = std::move(*pending[kind]);
                pending[kind].reset();
                auto cancel = std::make_shared<std::atomic<bool>>(false);
                running[kind] = cancel;
                busy = true;
                const std::uint64_t sliceBytes = sliceBytesForTests != 0 ? sliceBytesForTests : job.job.limits.countSliceBytes;
                const std::function<void()> hook = betweenSlices;
                lock.unlock();
                SearchJobResult result;
                const bool finished = RunSearchJob(job.job, job.ticket, *cancel, job.progress, sliceBytes,
                                                   [this, &hook] { return ShouldYield(hook); }, result);
                lock.lock();
                running[kind].reset();
                busy = false;
                if (!finished)
                {
                    // Parked: back to its slot with its progress and ticket, unless a newer Count, a Cancel
                    // or the stop superseded it (a parked Count never blocks Cancel or destruction).
                    if (!stop && !cancel->load() && job.ticket == latest[kind] && !pending[kind]) pending[kind] = std::move(job);
                }
                else if (!cancel->load() && job.ticket == latest[kind])
                    results.push_back(std::move(result));
                idle.notify_all();
            }
        }
    };

    SearchWorker::SearchWorker() : m_impl(std::make_unique<Impl>())
    {
        Impl* impl = m_impl.get();
        m_impl->thread = std::make_unique<Arcane::ServiceThread>("TextSearchWorker", [impl] { impl->Run(); }, [impl]
        {
            {
                std::lock_guard lock(impl->mutex);   // RequestStop's wake: the body's own lock, then notify
                impl->stop = true;
                for (auto& r : impl->running)
                    if (r) r->store(true);
            }
            impl->wake.notify_all();
        });
    }

    SearchWorker::~SearchWorker()
    {
        m_impl->thread.reset();   // ~ServiceThread: RequestStop (the wake above), then join
    }

    std::uint64_t SearchWorker::Submit(SearchJob job)
    {
        std::lock_guard lock(m_impl->mutex);
        const auto k = static_cast<std::size_t>(job.kind);
        const std::uint64_t ticket = m_impl->nextTicket++;
        m_impl->latest[k] = ticket;
        m_impl->pending[k] = Impl::Pending{ ticket, std::move(job) };
        if (m_impl->running[k]) m_impl->running[k]->store(true);
        m_impl->wake.notify_one();
        return ticket;
    }

    std::optional<SearchJobResult> SearchWorker::Poll()
    {
        std::lock_guard lock(m_impl->mutex);
        while (!m_impl->results.empty())
        {
            SearchJobResult r = std::move(m_impl->results.front());
            m_impl->results.pop_front();
            if (r.ticket == m_impl->latest[static_cast<std::size_t>(r.kind)]) return r;
        }
        return std::nullopt;
    }

    void SearchWorker::Cancel(SearchJobKind kind)
    {
        {
            std::lock_guard lock(m_impl->mutex);
            const auto k = static_cast<std::size_t>(kind);
            m_impl->latest[k] = m_impl->nextTicket++;                // anything in flight is now stale
            m_impl->pending[k].reset();
            if (m_impl->running[k]) m_impl->running[k]->store(true);
        }
        m_impl->idle.notify_all();                                   // a dropped pending job may leave the worker idle
    }

    void SearchWorker::SetSliceHookForTests(std::uint64_t sliceBytes, std::function<void()> betweenSlices)
    {
        std::lock_guard lock(m_impl->mutex);
        m_impl->sliceBytesForTests = sliceBytes;
        m_impl->betweenSlices = std::move(betweenSlices);
    }

    void SearchWorker::CancelAll()
    {
        for (const SearchJobKind k : { SearchJobKind::Find, SearchJobKind::ReplaceAll, SearchJobKind::Cursors, SearchJobKind::Count })
            Cancel(k);
    }

    bool SearchWorker::WaitIdle(std::chrono::milliseconds timeout)
    {
        std::unique_lock lock(m_impl->mutex);
        return m_impl->idle.wait_for(lock, timeout, [&] { return !m_impl->busy && !m_impl->AnyPending(); });
    }

    std::span<const ByteRange> VisibleMatchCache::Get(const RopeSnapshot& snapshot, const CompiledQuery& query, std::uint64_t generation,
                                                      std::uint32_t firstRow, std::uint32_t lastRow, const SearchLimits& limits)
    {
        if (m_valid && m_version == snapshot.version && m_generation == generation && m_firstRow == firstRow && m_lastRow == lastRow)
            return m_matches;
        SearchResult r = TextSearch::SearchRows(snapshot, query, firstRow, lastRow, limits);
        m_matches = std::move(r.matches);
        m_status = r.status;
        m_message = std::move(r.message);
        m_version = snapshot.version;
        m_generation = generation;
        m_firstRow = firstRow;
        m_lastRow = lastRow;
        m_valid = true;
        ++m_recomputes;
        return m_matches;
    }
}
