#pragma once

// TextSearch (text editor spec s4.2, s3.2, s9; TE4-4..6): find queries
// compiled once on TE3's PCRE2 wrapper, run against an immutable RopeSnapshot.
// Two paths (spec s4.2 "Contiguous input"):
//  - line by line, for every pattern that cannot match a line break: each line
//    is copied into a reused scratch string; a line longer than the window is
//    matched in overlapping windows with lookbehind context;
//  - multi-line, when the pattern can match a line break (or vim forced it): a
//    materialized copy of the snapshot, refused above multilineMaxBytes.
// Matches are byte ranges of ONE snapshot and are never anchors (spec s3.2):
// callers recompute them for the next version.

#include <Arcane/Modules/ArcaneTextApi.hpp>
#include <Arcane/Text/Core/Rope.hpp>
#include <Arcane/Text/Syntax/Regex.hpp>

#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace Arcane::Text
{
    struct SearchQuery
    {
        std::string text;
        bool regex = false;
        bool caseSensitive = false;
        bool wholeWord = false;
        bool forceMultiline = false;      // vim's \_x, \%^, \%$ (TE5c): always the multi-line path
        std::vector<ByteRange> scope;     // in-selection: a match must lie inside one range; empty = whole document
    };

    struct CompiledQuery
    {
        std::shared_ptr<const Regex> regex;   // null = an empty or an invalid query
        bool multiline = false;
        std::vector<ByteRange> scope;         // sorted, disjoint, non-empty
        std::string pattern;                  // the PCRE2 source that was compiled
        std::string error;                    // the compile error; "" for a valid or an empty query
        [[nodiscard]] bool Valid() const noexcept { return regex != nullptr; }
    };

    namespace TextSearch
    {
        // Every PCRE2 metacharacter backslash-escaped: plain text matches itself.
        [[nodiscard]] ARC_TEXT_API std::string EscapeLiteral(std::string_view text);
        // True when the pattern names a line break (\n \r \R \v, \x0a / \x{d}, \cJ, \012, a literal LF/CR)
        // or turns on dot-all ((?s)). \s and negated classes do NOT count: on the line path they simply
        // never see a line break, which is what a find-bar user expects.
        [[nodiscard]] ARC_TEXT_API bool PatternNeedsMultiline(std::string_view pcrePattern);
        // "(?:[<wordChars>]|[\p{L}\p{N}])": the grammar's word characters (vim's iskeyword, spec
        // s6.5/s11.3) plus every non-ASCII letter and digit. Two classes, not one: wordChars is a
        // class BODY that may begin or end with '-' (INI "A-Za-z0-9_-"), and a '-' next to \p{..}
        // inside one class is an invalid range. "[<wordChars>]" alone is valid whenever the grammar
        // compiled (TE3-8 compiles exactly that). Empty wordChars = "A-Za-z0-9_".
        [[nodiscard]] ARC_TEXT_API std::string WordClass(std::string_view wordChars);
        [[nodiscard]] ARC_TEXT_API std::vector<ByteRange> NormalizeScope(std::vector<ByteRange> scope);
        [[nodiscard]] ARC_TEXT_API CompiledQuery Compile(const SearchQuery& query, std::string_view wordChars);
    }
}
