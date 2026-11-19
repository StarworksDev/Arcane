#pragma once

// The find bar's background half (text editor spec s5.2, s3.2; TE4-8): one
// thread per owner that counts matches (the "3 of 17" total and the scrollbar
// histogram), finds the next match, and collects every match for Replace All
// or matches -> cursors -- always on a RopeSnapshot, never the live buffer, so
// a 400 MB log is searched while the user types. A newer job of a kind cancels
// the older one; a long line-path Count yields between slices (a byte budget,
// editor.text.searchCountSliceBytes, rounded up to a row boundary) to a pending
// Find, so Find Next lands one frame later even mid-count. Every result carries the snapshot it ran on: the UI maps its
// ranges forward through the edit log to the current version (D-R4, TE4-10;
// spec s3.2: matches are never anchors). VisibleMatchCache is the per-frame
// half: the visible rows' matches, recomputed for every new snapshot.
//
// A result's (and the cache's) status is TextSearch's, passed through with its
// message: MatchLimitHit, EngineError, TooLargeForMultiline and InvalidPattern
// are errors the find bar shows.

#include <Arcane/Modules/ArcaneTextApi.hpp>
#include <Arcane/Text/Core/TextBuffer.hpp>   // EditOp
#include <Arcane/Text/Core/TextSearch.hpp>

#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace Arcane::Text
{
    enum class SearchJobKind : std::uint8_t { Find = 0, ReplaceAll = 1, Cursors = 2, Count = 3 };   // also the run priority

    struct SearchJob
    {
        SearchJobKind kind = SearchJobKind::Count;
        RopeSnapshot snapshot;
        CompiledQuery query;
        SearchLimits limits;
        // Count
        ByteOffset current = 0;            // the active match's begin; its 1-based index is reported
        bool hasCurrent = false;
        std::uint32_t buckets = 0;         // scrollbar histogram buckets over buffer rows; 0 = none
        std::uint32_t visibleFirstRow = 0, visibleLastRow = 0;
        bool wantVisible = false;          // multi-line queries: the matches touching those rows
        // Count top-up (D-R4): count only the touched rows -- [baseFirstRow, baseLastRow] of `base`
        // and [firstRow, lastRow] of `snapshot` -- and report baseTotal - old + new. Line path only.
        bool topUp = false;
        RopeSnapshot base;                 // the snapshot the earlier (complete) count ran on
        std::uint32_t baseFirstRow = 0, baseLastRow = 0;
        std::uint32_t firstRow = 0, lastRow = 0;
        std::uint64_t baseTotal = 0;
        std::uint64_t baseCurrentIndex = 0;          // the active match's index in that count; 0 = unknown
        std::vector<std::uint32_t> baseBuckets;      // its histogram; the top-up adjusts it
        // Find
        ByteOffset from = 0;
        bool forward = true;
        bool wrap = true;
        bool notEmptyAtFrom = false;       // skip an empty match exactly at `from` (rev-2 4.6)
        // ReplaceAll
        std::string replacement;
        bool regexReplacement = false;
    };

    struct SearchJobResult
    {
        SearchJobKind kind = SearchJobKind::Count;
        std::uint64_t ticket = 0;
        std::uint64_t version = 0;                 // the snapshot's buffer version
        RopeSnapshot snapshot;                     // the snapshot the job ran on (TE4-10 maps ranges forward from it)
        SearchStatus status = SearchStatus::Complete;
        std::string message;
        std::uint64_t total = 0;                   // Count
        std::uint64_t currentIndex = 0;            // Count: 1-based; 0 = the current offset is not a match
        std::vector<std::uint32_t> bucketCounts;   // Count
        std::vector<ByteRange> visible;            // Count with wantVisible
        std::optional<ByteRange> found;            // Find
        std::vector<EditOp> edits;                 // ReplaceAll (expanded text) / Cursors (empty text)
    };

    class ARC_TEXT_API SearchWorker
    {
    public:
        SearchWorker();
        ~SearchWorker();
        SearchWorker(const SearchWorker&) = delete;
        SearchWorker& operator=(const SearchWorker&) = delete;

        std::uint64_t Submit(SearchJob job);            // supersedes a pending or running job of the same kind
        std::optional<SearchJobResult> Poll();          // UI thread; only the latest ticket of a kind surfaces
        void Cancel(SearchJobKind kind);
        void CancelAll();
        bool WaitIdle(std::chrono::milliseconds timeout);   // tests and shutdown paths

        // Tests only: the line-path Count slice budget in bytes (0 = each job's limits.countSliceBytes, whose
        // 0 means kDefaultCountSliceBytes) and
        // a callback the worker thread runs between slices, with no lock held (it may Submit). A slice
        // ends at the first row boundary at or past the budget, at least one row (a longer row is a
        // slice of its own). A line-path Count (and top-up) parks
        // between slices while a Find / ReplaceAll / Cursors job is pending and resumes after it with its
        // progress and ticket; a multi-line Count runs unsliced (bounded by multilineMaxBytes).
        void SetSliceHookForTests(std::uint64_t sliceBytes, std::function<void()> betweenSlices);

    private:
        struct Impl;
        std::unique_ptr<Impl> m_impl;
    };

    // The cache key is (snapshot version, query generation, row window): the limits are NOT part of it,
    // so a caller that changes the limits bumps the generation or calls Invalidate(). The span Get
    // returns points into the cache and stays valid until the next Get on it (or its destruction).
    class ARC_TEXT_API VisibleMatchCache
    {
    public:
        std::span<const ByteRange> Get(const RopeSnapshot& snapshot, const CompiledQuery& query, std::uint64_t queryGeneration,
                                       std::uint32_t firstRow, std::uint32_t lastRow, const SearchLimits& limits);
        [[nodiscard]] SearchStatus Status() const noexcept { return m_status; }
        [[nodiscard]] const std::string& Message() const noexcept { return m_message; }
        [[nodiscard]] std::uint64_t Recomputes() const noexcept { return m_recomputes; }
        void Invalidate() noexcept { m_valid = false; }

    private:
        std::vector<ByteRange> m_matches;
        SearchStatus m_status = SearchStatus::Complete;
        std::string m_message;
        std::uint64_t m_version = 0, m_generation = 0, m_recomputes = 0;
        std::uint32_t m_firstRow = 0, m_lastRow = 0;
        bool m_valid = false;
    };
}
