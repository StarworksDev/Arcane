#pragma once

// The syntax layer's shared vocabulary. The names are the plan skeleton's
// binding cross-chunk interfaces; TE3 adds members (never renames): run flags
// for bracket matching (s4.6), the partial-line resume point and resume
// state (s4.3), the long-line cap marker (s3.5) and the line's fold marker (s4.6).

#include <cstdint>
#include <memory>
#include <vector>

namespace Arcane::Text
{
    using ScopeId = std::uint32_t;   // ScopeTable id; 0 = no scope (draws in the default text colour)
    using StateId = std::uint32_t;   // StateTable id; 0 = the grammar's root state

    enum RunFlags : std::uint8_t
    {
        kRunNone    = 0,
        kRunString  = 1u << 0,   // inside (or is) a string.* scope, or an entity.name.key.* key (literal text)
        kRunComment = 1u << 1,   // inside (or is) a comment.* scope
    };

    struct TokenRun
    {
        std::uint32_t byteStart;
        ScopeId scope;
        std::uint8_t flags = kRunNone;
    };

    enum class FoldMarker : std::uint8_t { None, Begin, End };

    class CompiledGrammar;
    using GrammarSnapshot = std::shared_ptr<const CompiledGrammar>;

    // One tokenizer candidate the regex limit disabled for the rest of a line
    // (spec s4.2): the grammar that owns the rule, the rule index, and which of
    // its patterns (the tokenizer's candidate kind: rule, end, boundary end or
    // escape). The pointer is valid while the line's grammar snapshot lives --
    // a cache drops every row when its grammar changes.
    struct DisabledRuleRef
    {
        const CompiledGrammar* grammar = nullptr;
        std::uint32_t rule = 0;
        std::uint8_t kind = 0;
    };

    // What a partial line carries besides its region stack (endState), so a
    // resumed line is identical to an unbudgeted one (spec s4.3, plan rev 2
    // D-R3): the limit-disabled candidates and the zero-width step counter.
    // Empty (no allocation) on every complete line.
    struct LineResumeState
    {
        std::vector<DisabledRuleRef> disabled;
        std::uint32_t noProgress = 0;
    };

    struct LineTokens
    {
        std::vector<TokenRun> runs;     // run-length: each run lasts until the next one's byteStart
        StateId endState = 0;
        bool partial = false;           // the per-line budget ran out (s4.3)
        std::uint32_t resumeAt = 0;     // partial: runs cover [0, resumeAt); endState is the state AT resumeAt
        LineResumeState resume;         // partial: the rest of the tokenizer state at resumeAt; cleared when the line completes
        bool capped = false;            // longer than longLineMaxBytes: the last run (scope 0) starts at the cap (s3.5)
        FoldMarker foldMarker = FoldMarker::None;
    };
}
