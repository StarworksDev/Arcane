#include <Arcane/Text/Syntax/HighlightWorker.hpp>

#include <Arcane/Base/ServiceThread.hpp>

#include <algorithm>
#include <string>

namespace Arcane::Text
{
    void HighlightResultQueue::Push(HighlightResult result)
    {
        std::lock_guard lock(m_mutex);
        m_results.push_back(std::move(result));
    }

    std::vector<HighlightResult> HighlightResultQueue::TakeAll()
    {
        std::lock_guard lock(m_mutex);
        std::vector<HighlightResult> out;
        out.swap(m_results);
        return out;
    }

    bool HighlightResultQueue::Empty() const
    {
        std::lock_guard lock(m_mutex);
        return m_results.empty();
    }

    namespace
    {
        // The worker's sink: collects into the result on the worker's own thread (TE3-15 review, Important 1).
        class CollectProblems final : public ISyntaxProblemSink
        {
        public:
            explicit CollectProblems(std::vector<SyntaxProblem>& out) : m_out(out) {}
            void RegexLimitHit(const CompiledGrammar& grammar, std::uint32_t ruleIndex, std::string_view which) override
            {
                m_out.push_back(SyntaxProblem{ &grammar, ruleIndex, std::string(which) });
            }

        private:
            std::vector<SyntaxProblem>& m_out;
        };
    }

    HighlightResult RunHighlightJob(const HighlightJob& job, MatchScratch& scratch, const std::function<std::uint64_t()>& clock)
    {
        scratch.SetLimits(job.limits.regex);
        HighlightResult out;
        out.ticket = job.ticket;
        out.epoch = job.epoch;
        out.version = job.snapshot.version;
        out.grammarVersion = job.grammar->grammarVersion();
        out.firstRow = job.startRow;
        out.grammar = job.grammar;
        out.states = job.states;
        const Rope& rope = job.snapshot.rope;
        const std::uint32_t endRow = std::min(job.endRow, rope.LineCount());
        Tokenizer tokenizer(*job.grammar, *job.states, scratch);
        TokenizeOptions opt;
        opt.longLineMaxBytes = job.limits.longLineMaxBytes;
        opt.lineBudgetUs = job.limits.tokenizeLineBudgetUs;
        opt.clock = clock ? &clock : nullptr;
        CollectProblems problems(out.problems);
        opt.problems = &problems;
        const auto now = [&clock] { return clock ? clock() : SteadyNowUs(); };
        const std::uint64_t t0 = now();
        const auto overBudget = [&] { return job.limits.highlightFrameBudgetUs != 0 && now() - t0 >= job.limits.highlightFrameBudgetUs; };
        std::string line;
        StateId state = job.startState;
        for (std::uint32_t row = job.startRow; row < endRow; ++row)
        {
            if (row > job.startRow)
            {
                const std::size_t k = row - job.startRow - 1;
                if (k < job.knownStarts.size() && job.knownStarts[k] == state)
                {
                    out.converged = true;   // the cache already holds everything from here (s4.4)
                    break;
                }
                if (overBudget()) break;
            }
            CopyRowForTokenize(rope, row, job.limits.longLineMaxBytes, line);
            HighlightRowResult r;
            r.startState = state;
            if (row == job.startRow && job.resume)
            {
                r.tokens = *job.resume;
                tokenizer.ResumeLine(line, r.tokens, opt);
            }
            else
            {
                r.tokens = tokenizer.TokenizeLine(line, state, opt);
            }
            while (r.tokens.partial && !overBudget()) tokenizer.ResumeLine(line, r.tokens, opt);
            const bool partial = r.tokens.partial;
            state = r.tokens.endState;
            out.rows.push_back(std::move(r));
            if (partial) break;   // the next job resumes this row
        }
        return out;
    }

    ThreadedHighlightExecutor::ThreadedHighlightExecutor(std::function<std::uint64_t()> clock) : m_clock(std::move(clock))
    {
        // The house thread for long-lived blocking work (Arcane/Base/ServiceThread.hpp):
        // `main` is the whole loop; `wake` runs from RequestStop BEFORE the join and
        // must take the lock the loop waits under, then notify.
        m_thread = std::make_unique<ServiceThread>(
            "TextHighlight", [this] { Loop(); },
            [this] {
                {
                    std::lock_guard lock(m_mutex);
                    m_stopping = true;
                }
                m_wake.notify_all();
            });
    }

    ThreadedHighlightExecutor::~ThreadedHighlightExecutor()
    {
        m_thread.reset();   // RequestStop -> wake -> join, while every member the loop uses still exists
    }

    void ThreadedHighlightExecutor::Submit(HighlightJob job)
    {
        {
            std::lock_guard lock(m_mutex);
            if (job.urgent) m_jobs.push_front(std::move(job));
            else m_jobs.push_back(std::move(job));
        }
        m_wake.notify_one();
    }

    void ThreadedHighlightExecutor::WaitIdle()
    {
        std::unique_lock lock(m_mutex);
        m_idle.wait(lock, [this] { return m_jobs.empty() && !m_running; });
    }

    std::size_t ThreadedHighlightExecutor::Pending() const
    {
        std::lock_guard lock(m_mutex);
        return m_jobs.size();
    }

    void ThreadedHighlightExecutor::Loop()
    {
        MatchScratch scratch{ RegexLimits{} };   // this thread's PCRE2 state; nothing mutable is shared (s4.2)
        const std::function<std::uint64_t()>& clock = m_clock;
        for (;;)
        {
            HighlightJob job;
            {
                std::unique_lock lock(m_mutex);
                m_wake.wait(lock, [this] { return m_stopping || !m_jobs.empty(); });
                if (m_stopping) return;   // queued jobs are dropped: each owns its result queue, nothing waits on them
                job = std::move(m_jobs.front());
                m_jobs.pop_front();
                m_running = true;
            }
            HighlightResult result = RunHighlightJob(job, scratch, clock);
            job.results->Push(std::move(result));
            {
                std::lock_guard lock(m_mutex);
                m_running = false;
            }
            m_idle.notify_all();
        }
    }

    void ManualHighlightExecutor::Submit(HighlightJob job)
    {
        if (job.urgent) m_jobs.push_front(std::move(job));
        else m_jobs.push_back(std::move(job));
    }

    bool ManualHighlightExecutor::RunNext()
    {
        if (m_jobs.empty()) return false;
        HighlightJob job = std::move(m_jobs.front());
        m_jobs.pop_front();
        job.results->Push(RunHighlightJob(job, m_scratch, m_clock));
        return true;
    }

    std::size_t ManualHighlightExecutor::RunAll()
    {
        std::size_t n = 0;
        while (RunNext()) ++n;
        return n;
    }
}
