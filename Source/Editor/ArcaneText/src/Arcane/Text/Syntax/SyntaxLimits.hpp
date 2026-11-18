#pragma once

// The syntax engine's tunables, as plain numbers. The ArcaneText library
// never reads a cvar (the CommandStack precedent, App/UndoSettings.hpp): the
// editor maps editor.text.* into this with Editor::ToSyntaxLimits and pushes
// it into each HighlightCache. A zero means "no bound" for every field EXCEPT
// syncCatchUpLines, where 0 means "the UI thread never tokenizes" (the
// setting's own meaning). Tests use the zeros; the settings' ranges keep
// production values non-zero.

#include <Arcane/Text/Syntax/Regex.hpp>

#include <cstdint>

namespace Arcane::Text
{
    struct SyntaxLimits
    {
        std::uint64_t syntaxMaxBytes = 0;          // editor.text.syntaxMaxMB, in bytes (s3.5); 0 = no size gate
        std::uint32_t longLineMaxBytes = 0;        // editor.text.longLineMaxBytes (s3.5); 0 = no cap
        std::uint32_t tokenizeLineBudgetUs = 0;    // editor.text.tokenizeLineBudgetUs (s4.3); 0 = no per-line budget
        std::uint32_t highlightFrameBudgetUs = 0;  // editor.text.highlightFrameBudgetMs, in us (s4.4); 0 = a job runs to its end row
        std::uint32_t syncCatchUpLines = 0;        // editor.text.syncCatchUpLines (s4.4); 0 = no UI catch-up at all
        std::uint32_t syncCatchUpBudgetUs = 0;     // editor.text.syncCatchUpBudgetUs (s4.4); 0 = lines bound only
        std::uint32_t bracketScanMaxLines = 0;     // editor.text.bracketScanMaxLines (s4.6); 0 = unbounded
        RegexLimits   regex;                       // editor.text.regexMatchLimit / regexDepthLimit (s4.2); 0 = PCRE2 default
    };
}
