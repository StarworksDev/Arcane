#include <Arcane/Text/Syntax/Tokenizer.hpp>

#include <Arcane/Core/Constant.hpp>

#include <algorithm>
#include <chrono>
#include <limits>

namespace Arcane::Text
{
    namespace
    {
        ARC_CONSTANT("loop guard, not a tunable: consecutive zero-width steps (empty begin/end delimiters) after which the tokenizer force-advances one code point")
        constexpr std::uint32_t kNoProgressLimit = 16;

        ARC_CONSTANT("check stride, not a tunable: tokenizer steps between clock reads for the per-line budget (the budget itself is editor.text.tokenizeLineBudgetUs)")
        constexpr std::uint32_t kBudgetCheckStride = 16;

        constexpr std::size_t kUnsetGroup = std::numeric_limits<std::size_t>::max();
    }

    std::uint64_t SteadyNowUs() noexcept
    {
        return static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::microseconds>(
            std::chrono::steady_clock::now().time_since_epoch()).count());
    }

    Tokenizer::Tokenizer(const CompiledGrammar& root, StateTable& states, MatchScratch& scratch)
        : m_root(root), m_states(states), m_scratch(scratch)
    {
    }

    LineTokens Tokenizer::TokenizeLine(std::string_view line, StateId start, const TokenizeOptions& options)
    {
        LineTokens out;
        const bool capped = options.longLineMaxBytes != 0 && line.size() > options.longLineMaxBytes;
        const std::string_view subject = capped ? line.substr(0, options.longLineMaxBytes) : line;
        out.foldMarker = FoldMarkerOf(subject);
        std::vector<StateFrame> stack = m_root.LineLocal() ? std::vector<StateFrame>{} : m_states.Frames(start);
        m_disabled.clear();
        m_noProgress = 0;
        Finish(subject, line.size(), 0, stack, out, options);
        return out;
    }

    void Tokenizer::ResumeLine(std::string_view line, LineTokens& tokens, const TokenizeOptions& options)
    {
        if (!tokens.partial) return;
        const bool capped = options.longLineMaxBytes != 0 && line.size() > options.longLineMaxBytes;
        const std::string_view subject = capped ? line.substr(0, options.longLineMaxBytes) : line;
        std::vector<StateFrame> stack = m_states.Frames(tokens.endState);
        m_disabled = std::move(tokens.resume.disabled);   // a resumed line continues the unbudgeted line (D-R3)
        m_noProgress = tokens.resume.noProgress;
        tokens.resume = {};
        Finish(subject, line.size(), tokens.resumeAt, stack, tokens, options);
    }

    void Tokenizer::Finish(std::string_view subject, std::size_t lineSize, std::size_t pos, std::vector<StateFrame>& stack,
                           LineTokens& out, const TokenizeOptions& options)
    {
        const std::size_t stopped = Run(subject, pos, stack, out, options);
        if (stopped < subject.size())
        {
            out.partial = true;
            out.resumeAt = static_cast<std::uint32_t>(stopped);
            out.endState = m_states.Intern(stack);
            out.resume.disabled = m_disabled;
            out.resume.noProgress = m_noProgress;
            return;
        }
        out.partial = false;
        out.resumeAt = 0;
        out.resume = {};
        if (lineSize > subject.size())
        {
            // The long-line cap (spec s3.5): the rest draws plain and the next
            // line restarts from the root -- identically in every mode.
            Emit(out, subject.size(), lineSize, 0, kRunNone);
            out.capped = true;
            out.endState = StateTable::kRoot;
            return;
        }
        // Line-local (spec s4.1): whatever is still open is force-closed here.
        out.endState = m_root.LineLocal() ? StateTable::kRoot : m_states.Intern(stack);
    }

    FoldMarker Tokenizer::FoldMarkerOf(std::string_view subject)
    {
        const GrammarRules& g = m_root.Rules();
        if (g.FoldBegin() && m_scratch.Match(*g.FoldBegin(), subject, 0) == MatchStatus::Match) return FoldMarker::Begin;
        if (g.FoldEnd() && m_scratch.Match(*g.FoldEnd(), subject, 0) == MatchStatus::Match) return FoldMarker::End;
        return FoldMarker::None;
    }

    // The disabled-rule key of a candidate kind. End and BoundaryEnd both search the rule's `end` regex,
    // so they share one key: a limit hit on either disables both, and "end" is reported once per line.
    std::uint8_t Tokenizer::DisabledKindOf(Candidate::Kind kind) noexcept
    {
        return static_cast<std::uint8_t>(kind == Candidate::Kind::BoundaryEnd ? Candidate::Kind::End : kind);
    }

    bool Tokenizer::Disabled(const Candidate& c) const noexcept
    {
        const auto kind = DisabledKindOf(c.kind);
        for (const DisabledRuleRef& d : m_disabled)
            if (d.grammar == c.grammar && d.rule == c.rule && d.kind == kind) return true;
        return false;
    }

    void Tokenizer::OnLimitHit(const Candidate& c, const TokenizeOptions& options)
    {
        m_disabled.push_back({ c.grammar, c.rule, DisabledKindOf(c.kind) });
        if (!options.problems) return;
        const CompiledRule& r = RuleOf(c);
        std::string_view which = "match";
        switch (c.kind)
        {
            case Candidate::Kind::End:
            case Candidate::Kind::BoundaryEnd: which = "end"; break;
            case Candidate::Kind::Escape:      which = "escape"; break;
            case Candidate::Kind::Rule:        which = r.kind == RuleDesc::Kind::Match ? "match" : "begin"; break;
        }
        options.problems->RegexLimitHit(*c.grammar, c.rule, which);
    }

    void CopyRowForTokenize(const Rope& rope, std::uint32_t row, std::uint32_t longLineMaxBytes, std::string& out)
    {
        out.clear();
        const ByteOffset begin = rope.LineStart(row);
        ByteOffset end = rope.LineEnd(row);
        if (longLineMaxBytes != 0 && end - begin > longLineMaxBytes) end = begin + longLineMaxBytes + 1;
        rope.CopyTo(ByteRange{ begin, end }, out);
    }

    const CompiledRule& Tokenizer::RuleOf(const StateFrame& f) const { return f.grammar->Rules().Rule(f.rule); }
    const CompiledRule& Tokenizer::RuleOf(const Candidate& c) const { return c.grammar->Rules().Rule(c.rule); }

    const Regex& Tokenizer::RegexOf(const Candidate& c) const
    {
        const CompiledRule& r = RuleOf(c);
        switch (c.kind)
        {
            case Candidate::Kind::End:
            case Candidate::Kind::BoundaryEnd: return *r.end;
            case Candidate::Kind::Escape:      return *r.escape;
            case Candidate::Kind::Rule:        break;
        }
        return *r.match;   // a Match rule's token or a Region's begin
    }

    MatchFlags Tokenizer::FlagsOf(const Candidate& c, const CompiledRule& r) noexcept
    {
        if (c.kind == Candidate::Kind::Escape) return MatchFlags::NotEmpty;
        if (c.kind == Candidate::Kind::Rule && r.kind == RuleDesc::Kind::Match) return MatchFlags::NotEmpty;
        return MatchFlags::None;
    }

    ScopeRef Tokenizer::ContentScope(std::span<const StateFrame> stack) const
    {
        if (stack.empty()) return {};
        const CompiledRule& r = RuleOf(stack.back());
        return r.contentScope.id ? r.contentScope : r.scope;
    }

    // Every open region's content flags, so a nested scope (a nested match, a
    // capture, an escape, an embedded grammar's token) inside a string or
    // comment keeps kRunString / kRunComment for bracket skipping (s4.6).
    std::uint8_t Tokenizer::StackFlags(std::span<const StateFrame> stack) const
    {
        std::uint8_t f = kRunNone;
        for (const StateFrame& s : stack) f |= RuleOf(s).contentFlags;
        return f;
    }

    void Tokenizer::BuildCandidates(const std::vector<StateFrame>& stack)
    {
        m_candidates.clear();
        for (std::size_t i = 0; i + 1 < stack.size(); ++i)
            if (RuleOf(stack[i]).embed >= 0)
                m_candidates.push_back({ Candidate::Kind::BoundaryEnd, stack[i].grammar, stack[i].rule, static_cast<std::uint32_t>(i) });
        if (stack.empty())
        {
            for (const std::uint32_t r : m_root.Rules().RootRules()) m_candidates.push_back({ Candidate::Kind::Rule, &m_root, r, 0 });
        }
        else
        {
            const StateFrame top = stack.back();
            const std::uint32_t topIndex = static_cast<std::uint32_t>(stack.size() - 1);
            const CompiledRule& r = RuleOf(top);
            m_candidates.push_back({ Candidate::Kind::End, top.grammar, top.rule, topIndex });
            // embed == -1 is "no embed", never a slot: test it before Embed() (which also bounds-checks).
            if (r.embed >= 0)
            {
                if (const GrammarSnapshot& target = top.grammar->Embed(r.embed))
                    for (const std::uint32_t x : target->Rules().RootRules())
                        m_candidates.push_back({ Candidate::Kind::Rule, target.get(), x, 0 });
            }
            else
            {
                for (const std::uint32_t x : r.children) m_candidates.push_back({ Candidate::Kind::Rule, top.grammar, x, 0 });
            }
            if (r.escape) m_candidates.push_back({ Candidate::Kind::Escape, top.grammar, top.rule, topIndex });
        }
        m_slots.assign(m_candidates.size(), Slot{});
    }

    void Tokenizer::Emit(LineTokens& out, std::size_t begin, std::size_t end, ScopeId scope, std::uint8_t flags)
    {
        if (begin >= end) return;
        if (!out.runs.empty() && out.runs.back().scope == scope && out.runs.back().flags == flags) return;
        out.runs.push_back({ static_cast<std::uint32_t>(begin), scope, flags });
    }

    void Tokenizer::EmitMatch(LineTokens& out, std::string_view subject, const Slot& s, const CompiledRule& r,
                              std::span<const StateFrame> stack)
    {
        const std::uint8_t base = StackFlags(stack);
        if (!r.keywords.empty())
            if (const auto it = r.keywords.find(subject.substr(s.start, s.end - s.start)); it != r.keywords.end())
            {
                Emit(out, s.start, s.end, it->second.id, base | it->second.flags);
                return;
            }
        const ScopeRef whole = r.scope.id ? r.scope : ContentScope(stack);
        if (r.captures.empty())
        {
            Emit(out, s.start, s.end, whole.id, base | whole.flags);
            return;
        }
        m_segments.assign(1, Segment{ s.start, s.end, whole });
        for (const auto& [group, ref] : r.captures)
        {
            if (2 * static_cast<std::size_t>(group) + 1 >= s.groups.size()) continue;
            std::size_t gb = s.groups[2 * static_cast<std::size_t>(group)], ge = s.groups[2 * static_cast<std::size_t>(group) + 1];
            if (gb == kUnsetGroup) continue;
            gb = std::clamp(gb, s.start, s.end);
            ge = std::clamp(ge, s.start, s.end);
            if (gb >= ge) continue;
            std::vector<Segment> next;
            next.reserve(m_segments.size() + 2);
            for (const Segment& seg : m_segments)
            {
                if (seg.end <= gb || seg.begin >= ge) { next.push_back(seg); continue; }
                if (seg.begin < gb) next.push_back({ seg.begin, gb, seg.scope });
                if (seg.end > ge) next.push_back({ ge, seg.end, seg.scope });
            }
            next.push_back({ gb, ge, ref });
            std::sort(next.begin(), next.end(), [](const Segment& a, const Segment& b) { return a.begin < b.begin; });
            m_segments = std::move(next);
        }
        for (const Segment& seg : m_segments) Emit(out, seg.begin, seg.end, seg.scope.id, base | seg.scope.flags);
    }

    std::size_t Tokenizer::Utf8Step(std::string_view s, std::size_t pos) noexcept
    {
        const auto byte = [&](std::size_t i) { return static_cast<unsigned char>(s[i]); };
        const unsigned char lead = byte(pos);
        std::size_t n = 1;
        if ((lead & 0xE0u) == 0xC0u) n = 2;
        else if ((lead & 0xF0u) == 0xE0u) n = 3;
        else if ((lead & 0xF8u) == 0xF0u) n = 4;
        if (pos + n > s.size()) return 1;
        for (std::size_t i = 1; i < n; ++i)
            if ((byte(pos + i) & 0xC0u) != 0x80u) return 1;   // an invalid byte is its own step (spec s3.5)
        return n;
    }

    std::size_t Tokenizer::Run(std::string_view subject, std::size_t pos, std::vector<StateFrame>& stack, LineTokens& out,
                               const TokenizeOptions& options)
    {
        const auto now = [&options] { return options.clock ? (*options.clock)() : SteadyNowUs(); };
        const std::uint64_t t0 = options.lineBudgetUs ? now() : 0;
        std::uint32_t steps = 0;
        BuildCandidates(stack);
        for (;;)
        {
            // Never at pos == size: Finish reads a stop there as a finished line, and a zero-width end
            // ("$", "(?=...)") may still close a region at EOL. The steps left there are bounded by
            // kNoProgressLimit.
            if (options.lineBudgetUs && pos < subject.size() && steps > 0 && steps % kBudgetCheckStride == 0 &&
                now() - t0 >= options.lineBudgetUs)
                return pos;   // partial: the caller records resumeAt = pos and the state here

            std::size_t best = m_candidates.size();
            std::size_t bestStart = std::numeric_limits<std::size_t>::max();
            for (std::size_t i = 0; i < m_candidates.size(); ++i)
            {
                Slot& s = m_slots[i];
                const Regex& re = RegexOf(m_candidates[i]);
                if (!s.known && Disabled(m_candidates[i]))
                {
                    s.known = true;
                    s.none = true;
                }
                if (!s.known || (re.UsesStartAnchor() && !Disabled(m_candidates[i])) || (!s.none && s.start < pos))
                {
                    s.known = true;
                    const MatchStatus status = m_scratch.Match(re, subject, pos, FlagsOf(m_candidates[i], RuleOf(m_candidates[i])));
                    if (status == MatchStatus::Match)
                    {
                        s.none = false;
                        (void)m_scratch.Group(0, s.start, s.end);
                        const std::uint32_t slots = m_scratch.GroupSlots();
                        s.groups.assign(2 * static_cast<std::size_t>(slots), kUnsetGroup);
                        for (std::uint32_t g = 0; g < slots; ++g) (void)m_scratch.Group(g, s.groups[2 * g], s.groups[2 * g + 1]);
                    }
                    else
                    {
                        s.none = true;   // NoMatch, LimitHit (skipped for the rest of the line) or Error
                        if (status == MatchStatus::LimitHit) OnLimitHit(m_candidates[i], options);
                    }
                }
                if (!s.none && s.start < bestStart)
                {
                    best = i;
                    bestStart = s.start;
                }
            }

            if (best == m_candidates.size())
            {
                const ScopeRef c = ContentScope(stack);
                Emit(out, pos, subject.size(), c.id, StackFlags(stack));
                return subject.size();
            }

            const Candidate c = m_candidates[best];
            m_winner = m_slots[best];
            const ScopeRef content = ContentScope(stack);
            Emit(out, pos, m_winner.start, content.id, StackFlags(stack));
            const std::size_t before = pos;
            const CompiledRule& r = RuleOf(c);
            switch (c.kind)
            {
                case Candidate::Kind::Rule:
                    if (r.kind == RuleDesc::Kind::Match)
                    {
                        EmitMatch(out, subject, m_winner, r, stack);
                    }
                    else
                    {
                        const ScopeRef delim = r.scope.id ? r.scope : content;
                        Emit(out, m_winner.start, m_winner.end, delim.id, StackFlags(stack) | delim.flags);
                        stack.push_back({ c.grammar, c.rule });
                        BuildCandidates(stack);
                    }
                    break;
                case Candidate::Kind::Escape:
                    Emit(out, m_winner.start, m_winner.end, content.id, StackFlags(stack));
                    break;
                case Candidate::Kind::End:
                case Candidate::Kind::BoundaryEnd:
                {
                    const std::size_t keep = c.kind == Candidate::Kind::End ? stack.size() - 1 : c.frame;
                    const std::span<const StateFrame> parent(stack.data(), keep);
                    const ScopeRef delim = r.scope.id ? r.scope : ContentScope(parent);
                    Emit(out, m_winner.start, m_winner.end, delim.id, StackFlags(parent) | delim.flags);
                    stack.resize(keep);
                    BuildCandidates(stack);
                    break;
                }
            }
            pos = m_winner.end;
            ++steps;

            if (pos == before)
            {
                if (++m_noProgress > kNoProgressLimit)
                {
                    if (pos >= subject.size()) return subject.size();
                    const std::size_t step = Utf8Step(subject, pos);
                    const ScopeRef here = ContentScope(stack);
                    Emit(out, pos, pos + step, here.id, StackFlags(stack));
                    pos += step;
                    m_noProgress = 0;
                }
            }
            else
            {
                m_noProgress = 0;
            }
        }
    }
}
