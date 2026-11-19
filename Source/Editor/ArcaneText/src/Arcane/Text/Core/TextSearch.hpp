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

#include <Arcane/Core/Constant.hpp>
#include <Arcane/Modules/ArcaneTextApi.hpp>
#include <Arcane/Text/Core/Rope.hpp>
#include <Arcane/Text/Syntax/Regex.hpp>

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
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

    enum class SearchStatus : std::uint8_t
    {
        Complete,               // every match in the window was reported (or the callback stopped early)
        EmptyQuery,
        InvalidPattern,
        MatchLimitHit,          // a regex limit stopped the scan (spec s4.2): reported, never a hang
        MaxMatchesHit,          // the caller's cap (SearchLimits::maxMatches)
        TooLargeForMultiline,   // the multi-line path refused the file (editor.text.multilineSearchMaxMB)
        Deferred,               // a per-frame row query met a multi-line pattern: the worker owns it
        Cancelled,
        EngineError,            // the regex engine failed (out of memory): not the pattern's fault
    };

    // editor.text.searchCountSliceBytes' default, spelled once: TextSettings' default is written from it,
    // and SearchWorker falls back to it when a job's limits carry 0 (TE4-8 fix round 2b).
    ARC_CONSTANT("a change would be a bug: the one spelling of editor.text.searchCountSliceBytes' default (provisional; TE6-19/20 measure it)")
    inline constexpr std::uint64_t kDefaultCountSliceBytes = 1048576;

    struct SearchLimits
    {
        RegexLimits   regex{};                // editor.text.regexMatchLimit / regexDepthLimit
        std::uint64_t lineWindowBytes = 0;    // editor.text.longLineMaxBytes; 0 = never window
        std::uint64_t multilineMaxBytes = 0;  // editor.text.multilineSearchMaxMB, in bytes
        std::uint64_t maxMatches = 0;         // a caller's cap for Search(); 0 = none
        std::uint64_t countSliceBytes = kDefaultCountSliceBytes;   // editor.text.searchCountSliceBytes: SearchWorker's
                                              // line-path Count slice; ends at the first row boundary at or past it
                                              // (at least one row); 0 also means kDefaultCountSliceBytes
    };

    struct SearchHit
    {
        ByteRange          range;             // absolute, in the snapshot
        std::uint32_t      row = 0;           // the row the match begins on
        std::string_view   subject;           // the scratch the regex ran on; valid during the callback only
        ByteOffset         subjectBase = 0;   // absolute offset of subject[0]
        const MatchScratch* match = nullptr;  // capture groups (Group(i, b, e)), subject-relative
        std::uint32_t      captureCount = 0;  // the pattern's capture groups (Regex::CaptureCount): "$10" names group 10 iff >= 10
    };

    struct SearchResult
    {
        std::vector<ByteRange> matches;
        SearchStatus status = SearchStatus::Complete;
        std::string message;                  // for the find bar / vim message line when not Complete
        std::uint64_t version = 0;            // the snapshot's buffer version
    };

    using SearchHitFn = std::function<bool(const SearchHit&)>;   // return false to stop

    namespace TextSearch
    {
        // Every match whose begin lies in [window.begin, window.end), in document order.
        ARC_TEXT_API SearchStatus ForEachMatch(const RopeSnapshot& snapshot, const CompiledQuery& query, ByteRange window,
                                               const SearchLimits& limits, const std::atomic<bool>* cancel, const SearchHitFn& onHit,
                                               std::string* message);
        // Spec s9: the pure whole-document search (the find bar's worker; spec 2's Find in Files).
        [[nodiscard]] ARC_TEXT_API SearchResult Search(const RopeSnapshot& snapshot, const CompiledQuery& query, const SearchLimits& limits,
                                                       const std::atomic<bool>* cancel = nullptr);
        // The matches beginning on rows [firstRow, lastRow] (the visible range). Line path only:
        // a multi-line query returns Deferred.
        [[nodiscard]] ARC_TEXT_API SearchResult SearchRows(const RopeSnapshot& snapshot, const CompiledQuery& query,
                                              std::uint32_t firstRow, std::uint32_t lastRow, const SearchLimits& limits);
        // Forward: the first match beginning at or after `from`; backward: the last one beginning
        // before `from`; `wrap` continues from the other end. `notEmptyAtFrom` (forward only) skips
        // an empty match exactly at `from` -- the next match after an empty one (rev-2 4.6).
        [[nodiscard]] ARC_TEXT_API std::optional<ByteRange> FindNext(const RopeSnapshot& snapshot, const CompiledQuery& query, ByteOffset from,
                                                        bool forward, bool wrap, const SearchLimits& limits, SearchStatus* status,
                                                        const std::atomic<bool>* cancel = nullptr, std::string* message = nullptr,
                                                        bool notEmptyAtFrom = false);
    }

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
