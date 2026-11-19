#pragma once

// The highlight worker (spec s4.4): tokenizing jobs over immutable
// RopeSnapshots, results handed to the UI thread through a queue. See the
// TE3-15 task text.

#include <Arcane/Text/Core/Rope.hpp>
#include <Arcane/Text/Syntax/Grammar.hpp>
#include <Arcane/Text/Syntax/StateTable.hpp>
#include <Arcane/Text/Syntax/SyntaxLimits.hpp>
#include <Arcane/Text/Syntax/SyntaxTypes.hpp>
#include <Arcane/Text/Syntax/Tokenizer.hpp>

#include <Arcane/Modules/ArcaneTextApi.hpp>

#include <condition_variable>
#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

namespace Arcane { class ServiceThread; }   // Arcane/Base/ServiceThread.hpp (ArcaneCore)

namespace Arcane::Text
{
    // A regex-limit report the worker collected (TE3-15 review, Important 1): the worker never calls
    // a sink, it records the report in its result and the UI thread forwards it to the cache's
    // ISyntaxProblemSink when it applies the result. `grammar` points into the result's held
    // GrammarSnapshot (the root or one it links), so it is valid while the result is.
    struct SyntaxProblem
    {
        const CompiledGrammar* grammar = nullptr;
        std::uint32_t ruleIndex = 0;
        std::string which;   // "match", "begin", "end" or "escape"
    };

    struct HighlightRowResult
    {
        StateId startState = StateTable::kRoot;
        LineTokens tokens;
    };

    struct HighlightResult
    {
        std::uint64_t ticket = 0;
        std::uint64_t epoch = 0;            // the cache session the StateIds belong to
        std::uint64_t version = 0;          // the snapshot's buffer version
        std::uint64_t grammarVersion = 0;
        std::uint32_t firstRow = 0;         // in version-`version` coordinates
        std::vector<HighlightRowResult> rows;
        bool converged = false;             // stopped because row firstRow + rows.size() starts in its known state
        std::vector<SyntaxProblem> problems;  // regex-limit reports, in the order the worker hit them
        // Held like the job's (carry TE3-14/TE3-15): the rows' StateIds index `states`, whose frames -- and a
        // partial row's resume data -- point into `grammar`. Whoever holds the result holds both, so neither
        // can be freed (or its address reused, ABA) under it. Apply only when epoch AND grammar match the cache.
        GrammarSnapshot grammar;
        std::shared_ptr<StateTable> states;
    };

    class ARC_TEXT_API HighlightResultQueue
    {
    public:
        void Push(HighlightResult result);
        [[nodiscard]] std::vector<HighlightResult> TakeAll();
        [[nodiscard]] bool Empty() const;

    private:
        mutable std::mutex m_mutex;
        std::vector<HighlightResult> m_results;
    };

    struct HighlightJob
    {
        std::uint64_t ticket = 0;
        std::uint64_t epoch = 0;
        RopeSnapshot snapshot;
        GrammarSnapshot grammar;                      // held: a reload cannot free it under the job
        std::shared_ptr<StateTable> states;           // the cache session's table, held likewise
        std::uint32_t startRow = 0;
        StateId startState = StateTable::kRoot;
        std::optional<LineTokens> resume;             // startRow's partial tokens to continue
        std::uint32_t endRow = 0;                     // exclusive
        std::vector<StateId> knownStarts;             // [i] = the cache's start state of row startRow + 1 + i, kNoState if none
        SyntaxLimits limits;                          // the cache's limits: a resumed row continues under the ones it started with
        bool urgent = false;                          // visible rows are waiting on it (s4.4)
        std::shared_ptr<HighlightResultQueue> results;
    };

    // One slice, on the calling thread, with that thread's scratch. Pure: regex-limit
    // reports land in the result's `problems`, never in a sink.
    [[nodiscard]] ARC_TEXT_API HighlightResult RunHighlightJob(const HighlightJob& job, MatchScratch& scratch,
                                                               const std::function<std::uint64_t()>& clock);

    class ARC_TEXT_API IHighlightExecutor
    {
    public:
        virtual ~IHighlightExecutor() = default;
        virtual void Submit(HighlightJob job) = 0;
    };

    // Job order (both executors): an urgent job goes to the FRONT of the queue, any other to the back.
    // So urgent jobs run before every non-urgent one, and among urgent jobs the newest runs first
    // (LIFO) -- the newest urgent job is the one for the rows the view shows now. A job already running
    // is never preempted.
    class ARC_TEXT_API ThreadedHighlightExecutor final : public IHighlightExecutor
    {
    public:
        // `clock` (microseconds; empty = SteadyNowUs) is the worker thread's clock -- tests inject one.
        explicit ThreadedHighlightExecutor(std::function<std::uint64_t()> clock = {});
        ~ThreadedHighlightExecutor() override;
        void Submit(HighlightJob job) override;
        void WaitIdle();
        [[nodiscard]] std::size_t Pending() const;

    private:
        void Loop();

        mutable std::mutex m_mutex;
        std::condition_variable m_wake;
        std::condition_variable m_idle;
        std::deque<HighlightJob> m_jobs;
        bool m_running = false;
        bool m_stopping = false;                    // set by the ServiceThread's wake callback, under m_mutex
        std::function<std::uint64_t()> m_clock;     // read only by the worker thread after construction
        std::unique_ptr<ServiceThread> m_thread;    // created in the ctor body, reset first in the dtor (joins)
    };

    class ARC_TEXT_API ManualHighlightExecutor final : public IHighlightExecutor
    {
    public:
        explicit ManualHighlightExecutor(std::function<std::uint64_t()> clock = {}) : m_clock(std::move(clock)) {}
        void Submit(HighlightJob job) override;   // urgent first, LIFO among urgent (as ThreadedHighlightExecutor)
        [[nodiscard]] std::size_t Pending() const noexcept { return m_jobs.size(); }
        [[nodiscard]] const HighlightJob& Job(std::size_t i) const { return m_jobs[i]; }
        bool RunNext();
        std::size_t RunAll();

    private:
        std::deque<HighlightJob> m_jobs;
        MatchScratch m_scratch{ RegexLimits{} };   // the "worker thread's" scratch, distinct from the UI's
        std::function<std::uint64_t()> m_clock;
    };
}
