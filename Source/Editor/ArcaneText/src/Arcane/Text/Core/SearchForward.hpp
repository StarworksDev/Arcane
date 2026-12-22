#pragma once

// Search results across versions (text editor spec s3.2, D-R4; TE4-10). Matches are
// never anchors: a worker result computed at version V is carried to the current
// version through TE1's edit log with TE3-16's MapRowForward under TE1's gap rule --
// the highlight cache's mechanism, not a second one. A range whose rows an edit
// touched is dropped; every other row's bytes are unchanged, so its columns hold.

#include <Arcane/Modules/ArcaneTextApi.hpp>
#include <Arcane/Text/Core/Rope.hpp>
#include <Arcane/Text/Core/TextBuffer.hpp>

#include <cstdint>
#include <optional>
#include <span>

namespace Arcane::Text
{
    // EditsSince(from) when the log reaches back to `from` (TE1's gap rule, as TE3-14's Sync
    // applies it); nullopt = a gap, nothing can be carried. Empty = the buffer is still at `from`.
    [[nodiscard]] ARC_TEXT_API std::optional<std::span<const EditLogEntry>> EditsSinceCovered(const TextBuffer& buffer, std::uint64_t from);

    // `range` of `from` in `to`'s coordinates, `edits` taking `from` to `to`; nullopt when an edit
    // touched any row the range spans (a range ending at a row's start spans that row too).
    [[nodiscard]] ARC_TEXT_API std::optional<ByteRange> MapRangeForward(ByteRange range, const Rope& from, std::span<const EditLogEntry> edits,
                                                           const Rope& to);

    // The rows `edits` touched: [first, lastBefore] before them, [first, lastAfter] after. Every row
    // above `first` keeps its number and every row below the span keeps its distance from the end;
    // both are untouched (MapRowForward maps them the same way). nullopt = no edits.
    struct EditedRows
    {
        std::uint32_t first = 0;
        std::uint32_t lastBefore = 0;
        std::uint32_t lastAfter = 0;
    };
    [[nodiscard]] ARC_TEXT_API std::optional<EditedRows> EditedRowSpan(std::span<const EditLogEntry> edits, std::uint32_t rowsBefore);
}
