#pragma once

// A deterministic IHighlightText (edits are logged exactly like TE1's
// TextBuffer log contract), a full re-tokenize reference, and run equality.

#include <Arcane/Text/Core/Rope.hpp>
#include <Arcane/Text/Syntax/HighlightCache.hpp>
#include <Arcane/Text/Syntax/StateTable.hpp>
#include <Arcane/Text/Syntax/Tokenizer.hpp>

#include <algorithm>
#include <string>
#include <string_view>
#include <vector>

namespace Arcane::Test
{
    class FakeHighlightText final : public Arcane::Text::IHighlightText
    {
    public:
        explicit FakeHighlightText(std::string_view text) : m_rope(Arcane::Text::Rope::FromUtf8(text)) {}

        std::uint64_t Version() const override { return m_version; }
        Arcane::Text::RopeSnapshot Snapshot() const override { return Arcane::Text::RopeSnapshot{ m_rope, m_version }; }
        std::span<const Arcane::Text::EditLogEntry> EditsSince(std::uint64_t v) const override
        {
            const auto it = std::find_if(m_log.begin(), m_log.end(), [v](const Arcane::Text::EditLogEntry& e) { return e.version > v; });
            return { m_log.data() + (it - m_log.begin()), static_cast<std::size_t>(m_log.end() - it) };
        }
        // TE1's rule (TextBuffer::EditLogCovers): complete when v is current, or the oldest kept entry is v + 1 or older.
        bool EditLogCovers(std::uint64_t v) const override
        {
            if (v >= m_version) return true;
            return !m_log.empty() && m_log.front().version <= v + 1;
        }

        void Replace(Arcane::Text::ByteRange range, std::string_view text)
        {
            const std::uint32_t firstRow = m_rope.OffsetToPoint(range.begin).row;
            const std::uint32_t lastRowBefore = m_rope.OffsetToPoint(range.end).row;
            const auto newlines = static_cast<std::int64_t>(std::count(text.begin(), text.end(), '\n'));
            m_rope = m_rope.Replace(range, text);
            ++m_version;
            m_log.push_back({ m_version, firstRow, lastRowBefore,
                              static_cast<std::int32_t>(newlines - static_cast<std::int64_t>(lastRowBefore - firstRow)) });
        }
        void Insert(Arcane::Text::ByteOffset at, std::string_view text) { Replace({ at, at }, text); }
        void Append(std::string_view text) { Insert(m_rope.Size(), text); }
        Arcane::Text::ByteOffset RowStart(std::uint32_t row) const { return m_rope.LineStart(row); }
        Arcane::Text::ByteOffset RowEnd(std::uint32_t row) const { return m_rope.LineEnd(row); }
        std::uint32_t Rows() const { return m_rope.LineCount(); }
        std::string Text() const { return m_rope.ToString(); }
        void ForgetLog() { m_log.clear(); ++m_version; }   // a trimmed log: EditLogCovers(older) is false, the next sync sees a gap

    private:
        Arcane::Text::Rope m_rope;
        std::uint64_t m_version = 0;
        std::vector<Arcane::Text::EditLogEntry> m_log;
    };

    // The reference: every line tokenized whole, unbudgeted, under the same cap and regex limits as the cache.
    inline std::vector<Arcane::Text::LineTokens> FullTokenize(const Arcane::Text::Rope& rope, const Arcane::Text::CompiledGrammar& g,
                                                              std::uint32_t longLineMaxBytes, Arcane::Text::RegexLimits regex = {})
    {
        Arcane::Text::StateTable states;
        Arcane::Text::MatchScratch scratch{ regex };
        Arcane::Text::Tokenizer t(g, states, scratch);
        Arcane::Text::TokenizeOptions opt;
        opt.longLineMaxBytes = longLineMaxBytes;
        std::vector<Arcane::Text::LineTokens> out;
        Arcane::Text::StateId state = Arcane::Text::StateTable::kRoot;
        std::string line;
        for (std::uint32_t r = 0; r < rope.LineCount(); ++r)
        {
            line.clear();   // the WHOLE line: an independent reference for CopyRowForTokenize's cap+1 copy
            rope.CopyTo(Arcane::Text::ByteRange{ rope.LineStart(r), rope.LineEnd(r) }, line);
            out.push_back(t.TokenizeLine(line, state, opt));
            state = out.back().endState;
        }
        return out;
    }

    inline bool RunsEqual(const Arcane::Text::LineTokens& a, const Arcane::Text::LineTokens& b)
    {
        if (a.runs.size() != b.runs.size() || a.capped != b.capped || a.partial != b.partial || a.foldMarker != b.foldMarker) return false;
        for (std::size_t i = 0; i < a.runs.size(); ++i)
            if (a.runs[i].byteStart != b.runs[i].byteStart || a.runs[i].scope != b.runs[i].scope || a.runs[i].flags != b.runs[i].flags)
                return false;
        return true;
    }

    // Every READY row of `cache` equals the full re-tokenize of the current text ("nothing stale is ever applied"),
    // and no ready row is partial (plan rev 2 D-R3: a partial row is never ready).
    // Call it after BeginFrame, when the cache has synced to text.Version().
    inline bool ReadyRowsMatchFull(Arcane::Text::HighlightCache& cache, const FakeHighlightText& text, const Arcane::Text::CompiledGrammar& g,
                                   std::uint32_t longLineMaxBytes, Arcane::Text::RegexLimits regex = {})
    {
        const auto full = FullTokenize(text.Snapshot().rope, g, longLineMaxBytes, regex);
        for (std::uint32_t r = 0; r < cache.RowCount(); ++r)
            if (const Arcane::Text::LineTokens* t = cache.Peek(r); t && (t->partial || !RunsEqual(*t, full[r]))) return false;
        return true;
    }
}
