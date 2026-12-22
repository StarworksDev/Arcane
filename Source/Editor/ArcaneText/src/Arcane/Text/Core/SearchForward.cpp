#include <Arcane/Text/Core/SearchForward.hpp>

#include <Arcane/Text/Syntax/HighlightCache.hpp>   // MapRowForward (TE3-14/16)

#include <algorithm>
#include <limits>

namespace Arcane::Text
{
    std::optional<std::span<const EditLogEntry>> EditsSinceCovered(const TextBuffer& buffer, std::uint64_t from)
    {
        if (from == buffer.Version()) return std::span<const EditLogEntry>{};
        if (from > buffer.Version() || !buffer.EditLogCovers(from)) return std::nullopt;
        const std::span<const EditLogEntry> edits = buffer.EditsSince(from);
        if (edits.empty() || edits.front().version != from + 1) return std::nullopt;   // TE1's gap rule
        return edits;
    }

    std::optional<ByteRange> MapRangeForward(ByteRange range, const Rope& from, std::span<const EditLogEntry> edits, const Rope& to)
    {
        const std::uint32_t first = from.OffsetToPoint(range.begin).row;
        const std::uint32_t last = from.OffsetToPoint(range.end).row;
        std::optional<std::uint32_t> mappedFirst;
        for (std::uint32_t row = first; row <= last; ++row)   // a multi-line match: every row it spans survives, in step
        {
            const std::optional<std::uint32_t> mapped = MapRowForward(row, edits);
            if (!mapped) return std::nullopt;
            if (!mappedFirst) mappedFirst = *mapped;
            else if (*mapped != *mappedFirst + (row - first)) return std::nullopt;
        }
        const std::uint32_t mappedLast = *mappedFirst + (last - first);
        return ByteRange{ to.LineStart(*mappedFirst) + (range.begin - from.LineStart(first)),
                          to.LineStart(mappedLast) + (range.end - from.LineStart(last)) };
    }

    std::optional<EditedRows> EditedRowSpan(std::span<const EditLogEntry> edits, std::uint32_t rowsBefore)
    {
        if (edits.empty() || rowsBefore == 0) return std::nullopt;
        std::uint32_t first = std::numeric_limits<std::uint32_t>::max();
        std::int64_t rows = rowsBefore;                       // the row count before each entry
        std::int64_t tail = rowsBefore;                       // trailing rows no entry so far has touched
        for (const EditLogEntry& e : edits)
        {
            // Each entry is in the coordinates the one before it left (TE1's contract): rows above
            // its firstRow are not moved, rows after its lastRowBefore move by rowDelta untouched.
            first = std::min(first, e.firstRow);
            tail = std::min<std::int64_t>(tail, std::max<std::int64_t>(0, rows - 1 - static_cast<std::int64_t>(e.lastRowBefore)));
            rows += e.rowDelta;
        }
        EditedRows out;
        out.first = first;
        out.lastBefore = static_cast<std::uint32_t>(static_cast<std::int64_t>(rowsBefore) - 1 - tail);
        out.lastAfter = static_cast<std::uint32_t>(rows - 1 - tail);
        return out;
    }
}
