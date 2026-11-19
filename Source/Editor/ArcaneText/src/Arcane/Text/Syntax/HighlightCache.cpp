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
        if (m_mode == Mode::Stateful) ResolveFree();
        else if (m_mode == Mode::LineLocal) EvictLocal();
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
