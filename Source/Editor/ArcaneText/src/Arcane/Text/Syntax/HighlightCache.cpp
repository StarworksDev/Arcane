#include <Arcane/Text/Syntax/HighlightCache.hpp>

#include <Arcane/Core/Constant.hpp>

#include <algorithm>
#include <cassert>
#include <utility>

namespace Arcane::Text
{
    namespace
    {
        ARC_CONSTANT("capacity hint, not a tunable: line-local rows kept across frames; an evicted row costs one re-tokenize when it is drawn again")
        constexpr std::size_t kLocalCacheRows = 4096;
    }

    std::optional<std::uint32_t> MapRowForward(std::uint32_t row, std::span<const EditLogEntry> edits) noexcept
    {
        for (const EditLogEntry& e : edits)
        {
            if (row < e.firstRow) continue;
            if (row <= e.lastRowBefore) return std::nullopt;
            row = static_cast<std::uint32_t>(static_cast<std::int64_t>(row) + e.rowDelta);
        }
        return row;
    }

    HighlightCache::HighlightCache(const IHighlightText& text, GrammarSnapshot grammar, Services services, SyntaxLimits limits)
        : m_text(text), m_grammar(std::move(grammar)), m_services(std::move(services)), m_limits(limits)
    {
        assert(m_services.uiScratch && "HighlightCache needs the UI thread's MatchScratch");
        m_snapshot = m_text.Snapshot();
        m_syncedVersion = m_snapshot.version;
        m_mode = ModeFor();
        Reset();
    }

    HighlightCache::~HighlightCache() = default;

    HighlightCache::Mode HighlightCache::ModeFor() const
    {
        if (!m_grammar) return Mode::Disabled;
        if (m_grammar->LineLocal()) return Mode::LineLocal;   // any size, any scroll position (s4.4)
        if (m_limits.syntaxMaxBytes != 0 && m_snapshot.rope.Size() > m_limits.syntaxMaxBytes) return Mode::Disabled;
        return Mode::Stateful;
    }

    void HighlightCache::Reset()
    {
        ++m_epoch;
        // Always a NEW StateTable (a new session epoch), never the old one reused: its StateFrame::grammar
        // pointers point into the grammar it was built under, and a stale stack must never compare equal
        // to a new one (ABA on a reused grammar address). The tokenizer referencing the old table goes first.
        m_tokenizer.reset();
        m_states = std::make_shared<StateTable>();
        if (m_grammar) m_tokenizer.emplace(*m_grammar, *m_states, *m_services.uiScratch);
        m_local.clear();
        m_checkpoints.clear();
        if (m_mode == Mode::Stateful)
        {
            m_rows.Assign(m_snapshot.rope.LineCount());
            m_checkpoints.push_back(0);
        }
        else
        {
            m_rows.Assign(0);
        }
        ++m_contentGeneration;
        ++m_stats.resets;
    }

    void HighlightCache::SetGrammar(GrammarSnapshot grammar)
    {
        if (grammar == m_grammar) return;
        // The old snapshot stays alive until Reset() has dropped the StateTable and tokenizer built over it:
        // every holder of a StateTable also holds the grammar its frames point into (carry TE3-14/TE3-15).
        const GrammarSnapshot old = std::exchange(m_grammar, std::move(grammar));
        m_mode = ModeFor();
        Reset();
    }

    void HighlightCache::SetLimits(const SyntaxLimits& limits)
    {
        // The cap (s3.5) and the regex limits (s4.2: which rules a line skips) are part of every row's
        // final tokens; rows tokenized under mixed limits would differ from a full run, so start over
        // (finding 3.4). Budgets only change when a row finishes, never what it holds: no reset.
        // This is also what makes ResumeLine sound: a partial row is only ever resumed under the cap and
        // regex limits it started with, because any change to them discards every row first.
        const bool resultsChange = limits.longLineMaxBytes != m_limits.longLineMaxBytes ||
                                   limits.regex.matchLimit != m_limits.regex.matchLimit ||
                                   limits.regex.depthLimit != m_limits.regex.depthLimit;
        m_limits = limits;
        if (resultsChange) Reset();
    }

    std::uint32_t HighlightCache::Frontier() const noexcept
    {
        if (m_mode != Mode::Stateful) return 0;
        return m_checkpoints.empty() ? static_cast<std::uint32_t>(m_rows.size()) : m_checkpoints.front();
    }

    HighlightStats HighlightCache::Stats() const noexcept
    {
        HighlightStats s = m_stats;
        s.syncLinesThisFrame = m_frameLines;
        s.syncUsThisFrame = m_frameUs;
        return s;
    }

    std::uint64_t HighlightCache::Now() const { return m_services.clock ? m_services.clock() : SteadyNowUs(); }

    TokenizeOptions HighlightCache::Options(std::uint32_t budgetUs) const
    {
        TokenizeOptions o;
        o.longLineMaxBytes = m_limits.longLineMaxBytes;
        o.lineBudgetUs = budgetUs;
        o.clock = m_services.clock ? &m_services.clock : nullptr;
        o.problems = m_services.problems;
        return o;
    }

    void HighlightCache::AddCheckpoint(std::uint32_t row)
    {
        const auto it = std::lower_bound(m_checkpoints.begin(), m_checkpoints.end(), row);
        if (it == m_checkpoints.end() || *it != row) m_checkpoints.insert(it, row);
    }

    void HighlightCache::EraseCheckpoint(std::uint32_t row)
    {
        const auto it = std::lower_bound(m_checkpoints.begin(), m_checkpoints.end(), row);
        if (it != m_checkpoints.end() && *it == row) m_checkpoints.erase(it);
    }

    void HighlightCache::BeginFrame(std::uint32_t firstVisibleRow, std::uint32_t lastVisibleRow)
    {
        ++m_frame;
        m_firstVisible = firstVisibleRow;
        m_lastVisible = std::max(firstVisibleRow, lastVisibleRow);
        m_urgentLastFrame = m_wantUrgent;
        m_wantUrgent = false;
        m_frameLines = 0;
        m_frameUs = 0;
        Sync();
        if (const Mode mode = ModeFor(); mode != m_mode)
        {
            m_mode = mode;
            Reset();
        }
        DrainResults();
        if (m_mode == Mode::Stateful)
        {
            ResolveFree();
            Schedule();
        }
        else if (m_mode == Mode::LineLocal)
        {
            EvictLocal();
        }
    }

    void HighlightCache::DrainResults()
    {
        for (HighlightResult& r : m_results->TakeAll())
        {
            if (r.ticket == m_ticket) m_inFlight = false;
            ApplyResult(r);
        }
    }

    void HighlightCache::ApplyResult(HighlightResult& result)
    {
        // Never apply a result of another epoch or grammar (spec s4.4, carry TE3-15): its StateIds index
        // another session's StateTable. The epoch alone decides it (every SetGrammar/SetLimits/gap reset
        // bumps it); the grammar and table identity checks keep the rule even if that ever changes.
        if (m_mode != Mode::Stateful || !m_grammar || result.epoch != m_epoch || result.grammar != m_grammar ||
            result.states != m_states || result.grammarVersion != m_grammar->grammarVersion() ||
            result.version > m_syncedVersion)
        {
            ++m_stats.resultsDiscarded;   // another session, another grammar: its StateIds mean nothing here
            return;
        }
        std::span<const EditLogEntry> edits;
        if (result.version < m_syncedVersion)
        {
            edits = m_text.EditsSince(result.version);
            if (!m_text.EditLogCovers(result.version) || edits.empty() || edits.front().version != result.version + 1)
            {
                ++m_stats.resultsDiscarded;   // the log no longer reaches back to the result's version
                return;
            }
        }
        // The worker never calls a sink (TE3-15 review, Important 1): its reports are forwarded here, on
        // the UI thread, for a result of the cache's own grammar and session -- and only once the result is
        // known to be applied, so a discarded result (any reason above) reports nothing.
        if (m_services.problems)
        {
            for (const SyntaxProblem& p : result.problems)
                m_services.problems->RegexLimitHit(*p.grammar, p.ruleIndex, p.which);
        }
        if (!result.rows.empty()) m_lastJobRows = static_cast<std::uint32_t>(result.rows.size());
        std::optional<std::uint32_t> last;   // last stored row of the current contiguous block
        const auto closeBlock = [&] {
            if (last && *last + 1 < m_rows.size()) AddCheckpoint(*last + 1);   // the row after a block is verified against it
            last.reset();
        };
        std::uint64_t stored = 0;
        for (std::size_t i = 0; i < result.rows.size(); ++i)
        {
            const std::optional<std::uint32_t> mapped = MapRowForward(result.firstRow + static_cast<std::uint32_t>(i), edits);
            if (!mapped || *mapped >= m_rows.size() || *mapped < Frontier())
            {
                closeBlock();   // edited since (re-tokenized by the frontier work), gone, or already ready
                continue;
            }
            const std::uint32_t row = *mapped;
            HighlightRowResult& src = result.rows[i];
            HighlightRow& dst = m_rows[row];
            if (src.tokens.partial && dst.hasTokens && dst.tokens.partial && dst.startState == src.startState &&
                dst.tokens.resumeAt >= src.tokens.resumeAt)
            {
                closeBlock();   // the cache already holds this partial row at least as far along (it keeps its checkpoint)
                continue;
            }
            if (!last || row != *last + 1)
            {
                closeBlock();
                AddCheckpoint(row);   // a block's first row is verified against the row above it
            }
            dst.hasTokens = true;
            dst.startState = src.startState;
            dst.tokens = std::move(src.tokens);
            last = row;
            ++stored;
            if (dst.tokens.partial)
            {
                AddCheckpoint(row);   // a partial row is never ready: the frontier stops AT it until it completes (D-R3)
                closeBlock();         // and anything after it starts a new block
            }
        }
        closeBlock();
        ++m_stats.resultsApplied;
        m_stats.rowsFromWorker += stored;
        if (stored) ++m_contentGeneration;
        ResolveFree();
    }

    void HighlightCache::Schedule()
    {
        if (!m_services.executor || m_inFlight || !m_grammar) return;
        const auto rows = static_cast<std::uint32_t>(m_rows.size());
        const std::uint32_t visible = m_lastVisible - m_firstVisible + 1;
        const auto target = static_cast<std::uint32_t>(std::min<std::uint64_t>(rows, static_cast<std::uint64_t>(m_lastVisible) + 1 + visible));
        const std::uint32_t start = Frontier();
        if (start >= target) return;   // only as far as the view has been (s4.4)
        HighlightJob job;
        job.startState = start == 0 ? StateTable::kRoot : m_rows[start - 1].tokens.endState;   // ready, so complete (D-R3)
        if (const HighlightRow& f = m_rows[start]; f.hasTokens && f.tokens.partial && f.startState == job.startState)
            job.resume = f.tokens;   // the partial frontier row is resumed first, not restarted (D-R3)
        job.ticket = ++m_ticket;
        job.epoch = m_epoch;
        job.snapshot = m_snapshot;
        job.grammar = m_grammar;
        job.states = m_states;
        job.startRow = start;
        job.endRow = target;
        const std::uint32_t window = std::max(m_limits.syncCatchUpLines, 2 * m_lastJobRows);
        const auto knownEnd = static_cast<std::uint32_t>(std::min<std::uint64_t>(target, static_cast<std::uint64_t>(start) + 1 + window));
        for (std::uint32_t r = start + 1; r < knownEnd; ++r)
            job.knownStarts.push_back(m_rows[r].hasTokens ? m_rows[r].startState : kNoState);
        // The cache's own limits (carry TE3-14 596): a resumed partial row continues under the cap and
        // regex limits it started with, because any change to those resets the cache first (SetLimits).
        job.limits = m_limits;
        job.urgent = m_urgentLastFrame;   // Line() refused a visible row last frame (s4.4)
        job.results = m_results;
        m_inFlight = true;
        ++m_stats.jobsSubmitted;
        m_services.executor->Submit(std::move(job));
    }

    void HighlightCache::Sync()
    {
        if (m_text.Version() == m_syncedVersion) return;
        RopeSnapshot snap = m_text.Snapshot();
        const std::span<const EditLogEntry> edits = m_text.EditsSince(m_syncedVersion);
        const bool gap = !m_text.EditLogCovers(m_syncedVersion) || edits.empty() || edits.front().version != m_syncedVersion + 1;
        m_snapshot = std::move(snap);
        m_syncedVersion = m_snapshot.version;
        if (gap)
        {
            Reset();   // the log no longer covers our version: start over rather than guess (s4.4)
            return;
        }
        for (const EditLogEntry& e : edits)
        {
            if (m_mode == Mode::Stateful) ApplyEdit(e);
            else if (m_mode == Mode::LineLocal) ApplyEditLocal(e);
        }
        ++m_contentGeneration;
        assert(m_mode != Mode::Stateful || m_rows.size() == m_snapshot.rope.LineCount());
    }

    void HighlightCache::ApplyEdit(const EditLogEntry& e)
    {
        const std::uint32_t removed = e.lastRowBefore - e.firstRow + 1;
        const auto inserted = static_cast<std::uint32_t>(static_cast<std::int64_t>(removed) + e.rowDelta);
        m_rows.Replace(e.firstRow, removed, inserted);
        std::vector<std::uint32_t> next;
        next.reserve(m_checkpoints.size() + 2);
        for (const std::uint32_t cp : m_checkpoints)
        {
            if (cp < e.firstRow) next.push_back(cp);
            else if (cp > e.lastRowBefore) next.push_back(static_cast<std::uint32_t>(static_cast<std::int64_t>(cp) + e.rowDelta));
        }
        m_checkpoints = std::move(next);
        AddCheckpoint(e.firstRow);                                                // the edited rows: tokenize
        if (e.firstRow + inserted < m_rows.size()) AddCheckpoint(e.firstRow + inserted);   // the first row after them: verify
    }

    void HighlightCache::ApplyEditLocal(const EditLogEntry& e)
    {
        std::unordered_map<std::uint32_t, LocalRow> next;
        next.reserve(m_local.size());
        for (auto& [row, entry] : m_local)
        {
            if (row < e.firstRow) next.emplace(row, std::move(entry));
            else if (row > e.lastRowBefore)
                next.emplace(static_cast<std::uint32_t>(static_cast<std::int64_t>(row) + e.rowDelta), std::move(entry));
        }
        m_local = std::move(next);
    }

    void HighlightCache::ResolveFree()
    {
        while (!m_checkpoints.empty())
        {
            const std::uint32_t f = m_checkpoints.front();
            if (f >= m_rows.size())
            {
                m_checkpoints.erase(m_checkpoints.begin());
                continue;
            }
            // Every row above the frontier is ready, and a partial row never is (D-R3), so f - 1 is complete.
            assert(f == 0 || !m_rows[f - 1].tokens.partial);
            const StateId prevEnd = f == 0 ? StateTable::kRoot : m_rows[f - 1].tokens.endState;
            const HighlightRow& r = m_rows[f];
            // A partial row is not free work: Step (UI) or Schedule (worker, TE3-16) resumes it first.
            if (!r.hasTokens || r.tokens.partial || r.startState != prevEnd) return;
            m_checkpoints.erase(m_checkpoints.begin());   // converged: everything to the next checkpoint is ready
            ++m_contentGeneration;
        }
    }

    HighlightCache::StepResult HighlightCache::Step(std::uint32_t budgetUs)
    {
        if (m_checkpoints.empty()) return StepResult::Nothing;
        const std::uint32_t f = m_checkpoints.front();
        if (f >= m_rows.size())
        {
            m_checkpoints.erase(m_checkpoints.begin());
            return StepResult::Resolved;
        }
        const StateId prevEnd = f == 0 ? StateTable::kRoot : m_rows[f - 1].tokens.endState;   // ready, so complete (D-R3)
        HighlightRow& r = m_rows[f];
        const bool startsRight = r.hasTokens && r.startState == prevEnd;
        if (startsRight && !r.tokens.partial)
        {
            EraseCheckpoint(f);
            ++m_contentGeneration;
            return StepResult::Resolved;
        }
        m_services.uiScratch->SetLimits(m_limits.regex);   // the limits the worker's rows were made under (finding 3.4)
        CopyRowForTokenize(m_snapshot.rope, f, m_limits.longLineMaxBytes, m_line);
        if (startsRight)
        {
            m_tokenizer->ResumeLine(m_line, r.tokens, Options(budgetUs));   // the partial row at the frontier first (D-R3)
        }
        else
        {
            r.tokens = m_tokenizer->TokenizeLine(m_line, prevEnd, Options(budgetUs));
            r.hasTokens = true;
            r.startState = prevEnd;
        }
        if (!r.tokens.partial)
        {
            EraseCheckpoint(f);
            if (f + 1 < m_rows.size()) AddCheckpoint(f + 1);
        }
        // Still partial: the checkpoint stays AT f, so the row stays not-ready and the next Step resumes
        // it -- the buffer's last row included, which has no row after it to carry a checkpoint.
        ++m_contentGeneration;
        return StepResult::Tokenized;
    }

    const LineTokens* HighlightCache::Line(std::uint32_t row)
    {
        switch (m_mode)
        {
            case Mode::Disabled:  return nullptr;
            case Mode::LineLocal: return LocalLine(row);
            case Mode::Stateful:  break;
        }
        if (row >= m_rows.size()) return nullptr;
        if (row < Frontier()) return &m_rows[row].tokens;
        ResolveFree();
        if (row < Frontier()) return &m_rows[row].tokens;
        // Bounded UI catch-up (s4.4): only within syncCatchUpLines of the last
        // ready row, and only within the frame's line and time allowance.
        if (row - Frontier() >= m_limits.syncCatchUpLines)
        {
            m_wantUrgent = true;
            return nullptr;
        }
        while (row >= Frontier())
        {
            if (m_frameLines >= m_limits.syncCatchUpLines)
            {
                m_wantUrgent = true;
                break;
            }
            std::uint32_t budget = m_limits.tokenizeLineBudgetUs;
            if (m_limits.syncCatchUpBudgetUs != 0)
            {
                if (m_frameUs >= m_limits.syncCatchUpBudgetUs)
                {
                    m_wantUrgent = true;
                    break;
                }
                const auto left = static_cast<std::uint32_t>(m_limits.syncCatchUpBudgetUs - m_frameUs);
                budget = budget == 0 ? left : std::min(budget, left);
            }
            const std::uint64_t t0 = Now();
            const StepResult step = Step(budget);
            m_frameUs += Now() - t0;
            if (step == StepResult::Nothing) break;
            if (step == StepResult::Tokenized) ++m_frameLines;
            ResolveFree();
        }
        return row < Frontier() ? &m_rows[row].tokens : nullptr;
    }

    const LineTokens* HighlightCache::Peek(std::uint32_t row) const
    {
        switch (m_mode)
        {
            case Mode::Disabled:  return nullptr;
            case Mode::LineLocal:
            {
                const auto it = m_local.find(row);
                return it == m_local.end() || it->second.tokens.partial ? nullptr : &it->second.tokens;   // D-R3
            }
            case Mode::Stateful:  break;
        }
        return row < Frontier() && row < m_rows.size() ? &m_rows[row].tokens : nullptr;
    }

    const LineTokens* HighlightCache::LocalLine(std::uint32_t row)
    {
        if (row >= m_snapshot.rope.LineCount()) return nullptr;
        auto it = m_local.find(row);
        if (it == m_local.end())
        {
            m_services.uiScratch->SetLimits(m_limits.regex);
            CopyRowForTokenize(m_snapshot.rope, row, m_limits.longLineMaxBytes, m_line);
            LocalRow fresh{ m_tokenizer->TokenizeLine(m_line, StateTable::kRoot, Options(m_limits.tokenizeLineBudgetUs)), m_frame };
            it = m_local.emplace(row, std::move(fresh)).first;
            ++m_contentGeneration;
        }
        else
        {
            it->second.frame = m_frame;
            if (it->second.tokens.partial)
            {
                m_services.uiScratch->SetLimits(m_limits.regex);
                CopyRowForTokenize(m_snapshot.rope, row, m_limits.longLineMaxBytes, m_line);
                m_tokenizer->ResumeLine(m_line, it->second.tokens, Options(m_limits.tokenizeLineBudgetUs));
                ++m_contentGeneration;
            }
        }
        // A partial row is not ready (D-R3): it draws plain until a later request completes it.
        return it->second.tokens.partial ? nullptr : &it->second.tokens;
    }

    void HighlightCache::EvictLocal()
    {
        if (m_local.size() <= kLocalCacheRows) return;
        std::erase_if(m_local, [this](const auto& kv) { return kv.second.frame + 1 < m_frame; });
    }
}
