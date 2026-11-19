#pragma once

// The TextMate-style tokenizer (spec s4.3). One instance per thread per
// highlight session: it owns reusable scratch vectors and borrows that
// thread's MatchScratch; the grammar and the StateTable are shared.

#include <Arcane/Modules/ArcaneTextApi.hpp>
#include <Arcane/Text/Syntax/Grammar.hpp>
#include <Arcane/Text/Syntax/Regex.hpp>
#include <Arcane/Text/Syntax/StateTable.hpp>
#include <Arcane/Text/Syntax/SyntaxTypes.hpp>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <span>
#include <string_view>
#include <vector>

namespace Arcane::Text
{
    // Regex limit reports (spec s4.2). Called from the UI thread and the
    // worker, so implementations must be thread-safe.
    class ARC_TEXT_API ISyntaxProblemSink
    {
    public:
        virtual ~ISyntaxProblemSink() = default;
        // `which` is "match", "begin", "end" or "escape".
        virtual void RegexLimitHit(const CompiledGrammar& grammar, std::uint32_t ruleIndex, std::string_view which) = 0;
    };

    struct TokenizeOptions
    {
        std::uint32_t longLineMaxBytes = 0;                       // 0 = no cap (s3.5)
        std::uint32_t lineBudgetUs = 0;                           // 0 = no budget (s4.3)
        const std::function<std::uint64_t()>* clock = nullptr;    // microseconds; nullptr = SteadyNowUs
        ISyntaxProblemSink* problems = nullptr;
    };

    [[nodiscard]] ARC_TEXT_API std::uint64_t SteadyNowUs() noexcept;

    class ARC_TEXT_API Tokenizer
    {
    public:
        Tokenizer(const CompiledGrammar& root, StateTable& states, MatchScratch& scratch);

        // Tokenizes one line (no '\n') starting in `start`.
        [[nodiscard]] LineTokens TokenizeLine(std::string_view line, StateId start, const TokenizeOptions& options = {});

    private:
        struct Candidate
        {
            enum class Kind : std::uint8_t { Rule, End, BoundaryEnd, Escape };
            Kind kind = Kind::Rule;
            const CompiledGrammar* grammar = nullptr;
            std::uint32_t rule = 0;
            std::uint32_t frame = 0;   // End / BoundaryEnd / Escape: the stack index of the region
        };

        struct Slot
        {
            bool known = false;
            bool none = false;
            std::size_t start = 0;
            std::size_t end = 0;
            std::vector<std::size_t> groups;   // 2 per group slot; kUnsetGroup when a group did not participate
        };

        struct Segment
        {
            std::size_t begin = 0;
            std::size_t end = 0;
            ScopeRef scope;
        };

        // Tokenizes `subject` from `pos` in `stack`; returns where it stopped
        // (subject.size() when it reached the end).
        std::size_t Run(std::string_view subject, std::size_t pos, std::vector<StateFrame>& stack, LineTokens& out,
                        const TokenizeOptions& options);
        void BuildCandidates(const std::vector<StateFrame>& stack);
        [[nodiscard]] const CompiledRule& RuleOf(const StateFrame& f) const;
        [[nodiscard]] const CompiledRule& RuleOf(const Candidate& c) const;
        [[nodiscard]] const Regex& RegexOf(const Candidate& c) const;
        [[nodiscard]] static MatchFlags FlagsOf(const Candidate& c, const CompiledRule& r) noexcept;
        [[nodiscard]] ScopeRef ContentScope(std::span<const StateFrame> stack) const;
        [[nodiscard]] std::uint8_t StackFlags(std::span<const StateFrame> stack) const;
        void EmitMatch(LineTokens& out, std::string_view subject, const Slot& s, const CompiledRule& r, std::span<const StateFrame> stack);
        static void Emit(LineTokens& out, std::size_t begin, std::size_t end, ScopeId scope, std::uint8_t flags);
        [[nodiscard]] static std::size_t Utf8Step(std::string_view s, std::size_t pos) noexcept;

        const CompiledGrammar& m_root;
        StateTable& m_states;
        MatchScratch& m_scratch;
        std::vector<Candidate> m_candidates;
        std::vector<Slot> m_slots;
        Slot m_winner;
        std::vector<Segment> m_segments;
    };
}
