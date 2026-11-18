#include <Arcane/Text/Core/SearchWorker.hpp>

#include <Arcane/Base/ServiceThread.hpp>         // the engine's dedicated-thread wrapper (ArcaneCore)
#include <Arcane/Text/Core/SearchCommands.hpp>   // ExpandReplacement

#include <algorithm>
#include <array>
#include <atomic>
#include <condition_variable>
#include <deque>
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

        // D-R4's top-up: the base total, minus the base's matches on the touched base rows, plus the
        // matches on the touched rows now; the histogram and the active index adjusted the same way.
        void RunTopUp(const SearchJob& job, const std::atomic<bool>& cancel, SearchJobResult& out)
        {
            out.bucketCounts = job.baseBuckets;
            const auto buckets = static_cast<std::uint64_t>(out.bucketCounts.size());
            const std::uint64_t baseLines = job.base.rope.LineCount(), lines = job.snapshot.rope.LineCount();
            std::uint64_t dropped = 0, added = 0;
            out.status = TextSearch::ForEachMatch(job.base, job.query, RowsWindow(job.base.rope, job.baseFirstRow, job.baseLastRow),
                                                  job.limits, &cancel, [&](const SearchHit& h)
            {
                ++dropped;
                if (buckets > 0)
                    if (std::uint32_t& b = out.bucketCounts[static_cast<std::size_t>(std::uint64_t{ h.row } * buckets / baseLines)]; b > 0) --b;
                return true;
            }, &out.message);
            if (out.status != SearchStatus::Complete) return;
            const ByteRange now = RowsWindow(job.snapshot.rope, job.firstRow, job.lastRow);
            out.status = TextSearch::ForEachMatch(job.snapshot, job.query, now, job.limits, &cancel, [&](const SearchHit& h)
            {
                ++added;
                if (buckets > 0) ++out.bucketCounts[static_cast<std::size_t>(std::uint64_t{ h.row } * buckets / lines)];
                return true;
            }, &out.message);
            if (out.status != SearchStatus::Complete) return;
            out.total = job.baseTotal - std::min(job.baseTotal, dropped) + added;
            if (job.hasCurrent && job.baseCurrentIndex > 0)
            {
                if (now.end <= now.begin || job.current < now.begin)
                    out.currentIndex = job.baseCurrentIndex;                                  // above the edit: same matches before it
                else if (job.current >= now.end && job.baseCurrentIndex > dropped)
                    out.currentIndex = job.baseCurrentIndex - dropped + added;                // below it: shifted by the change
            }                                                                                 // inside it: unknown (0)
        }

        SearchJobResult RunSearchJob(const SearchJob& job, std::uint64_t ticket, const std::atomic<bool>& cancel)
        {
            SearchJobResult out;
            out.kind = job.kind;
            out.ticket = ticket;
            out.version = job.snapshot.version;
            out.snapshot = job.snapshot;
            if (!job.query.Valid())
            {
                out.status = job.query.error.empty() ? SearchStatus::EmptyQuery : SearchStatus::InvalidPattern;
                out.message = job.query.error;
                return out;
            }
            const Rope& rope = job.snapshot.rope;
            const ByteRange all{ 0, rope.Size() + 1 };
            switch (job.kind)
            {
            case SearchJobKind::Count:
            {
                if (job.topUp)
                {
                    RunTopUp(job, cancel, out);
                    break;
                }
                const std::uint32_t lines = rope.LineCount();
                if (job.buckets > 0) out.bucketCounts.assign(job.buckets, 0);
                ByteRange visible{};
                if (job.wantVisible)
                {
                    const std::uint32_t last = std::min(job.visibleLastRow, lines - 1);
                    visible = { rope.LineStart(std::min(job.visibleFirstRow, last)), rope.LineEnd(last) + 1 };
                }
                out.status = TextSearch::ForEachMatch(job.snapshot, job.query, all, job.limits, &cancel, [&](const SearchHit& h)
                {
                    ++out.total;
                    if (job.hasCurrent && h.range.begin == job.current) out.currentIndex = out.total;
                    if (job.buckets > 0)
                        ++out.bucketCounts[static_cast<std::size_t>(static_cast<std::uint64_t>(h.row) * job.buckets / lines)];
                    if (job.wantVisible && h.range.end >= visible.begin && h.range.begin < visible.end) out.visible.push_back(h.range);
                    return true;
                }, &out.message);
                break;
            }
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
            return out;
        }
    }

    struct SearchWorker::Impl
    {
        struct Pending { std::uint64_t ticket = 0; SearchJob job; };
        std::mutex mutex;
        std::condition_variable wake, idle;
        std::array<std::optional<Pending>, 4> pending;
        std::array<std::shared_ptr<std::atomic<bool>>, 4> running;
        std::array<std::uint64_t, 4> latest{};
        std::deque<SearchJobResult> results;
        std::uint64_t nextTicket = 1;
        bool busy = false;
        bool stop = false;                               // set by the ServiceThread's wake callback, under `mutex`
        // docs/onboarding.md: no ad-hoc std::thread. A count of a 400 MB log runs for seconds, so it
        // must not occupy a JobSystem worker (ServiceThread.hpp: JobSystem workers never block); the
        // engine's dedicated-thread wrapper owns the thread's name, stop flag, join and the crash
        // window's stack guarantee, and this Impl keeps its own queue (ServiceThread's documented shape).
        std::unique_ptr<Arcane::ServiceThread> thread;

        bool AnyPending() const { return std::any_of(pending.begin(), pending.end(), [](const auto& p) { return p.has_value(); }); }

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
                lock.unlock();
                SearchJobResult result = RunSearchJob(job.job, job.ticket, *cancel);
                lock.lock();
                running[kind].reset();
                busy = false;
                if (!cancel->load() && job.ticket == latest[kind]) results.push_back(std::move(result));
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
