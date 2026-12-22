#include <Arcane/Text/Core/FoldActions.hpp>

#include <Arcane/Text/Core/SearchCommands.hpp>   // AssignSelections

#include <algorithm>
#include <string>
#include <vector>

namespace Arcane::Text
{
    namespace
    {
        // The source a region folded from FoldModel::FoldableAt carries.
        FoldSource SourceAt(const FoldModel& folds, std::uint32_t header)
        {
            return folds.MarkerFoldEnd(header) ? FoldSource::Marker : FoldSource::Indent;
        }
    }

    std::optional<std::uint32_t> InnermostFoldHeader(const FoldModel& folds, const Rope& rope, std::uint32_t row, std::uint32_t tabSize)
    {
        if (folds.IsFoldedAt(rope, row) || folds.FoldableAt(rope, row, tabSize)) return row;
        std::optional<std::uint32_t> best;
        for (const FoldRange& f : folds.Folded(rope))                         // manual / marker folds around the row
            if (row > f.headerRow && row <= f.lastRow && (!best || f.headerRow > *best)) best = f.headerRow;
        // Indentation: the nearest less-indented non-blank row above whose region reaches the row.
        std::string line;
        const auto indentOf = [&](std::uint32_t r) -> std::optional<std::uint32_t>
        {
            line.clear();
            rope.CopyTo({ rope.LineStart(r), rope.LineEnd(r) }, line);
            if (FoldModel::IsBlank(line)) return std::nullopt;
            return FoldModel::IndentColumns(line, tabSize);
        };
        std::optional<std::uint32_t> need = indentOf(row);
        for (std::uint32_t h = row; h-- > 0;)
        {
            const std::optional<std::uint32_t> indent = indentOf(h);
            if (!indent || (need && *indent >= *need)) continue;
            if (const std::optional<FoldRange> r = FoldModel::IndentRegionAt(rope, h, tabSize); r && row <= r->lastRow)
            {
                if (!best || h > *best) best = h;
                break;
            }
            need = indent;
            if (*indent == 0) break;
        }
        return best;
    }

    void SyncDisplay(const FoldModel& folds, DisplayMap& display, const Rope& rope)
    {
        const std::vector<FoldRange> folded = folds.Folded(rope);
        display.SetFolds(folded, rope.LineCount());
    }

    namespace FoldCommands
    {
        bool MoveCaretsOutOfFolds(const FoldModel& folds, const DisplayMap& display, TextCommands& cmd)
        {
            const Rope& rope = cmd.Buffer().Text();
            const SelectionSet& sels = cmd.Selections();
            const std::vector<FoldRange> folded = folds.Folded(rope);
            std::vector<ByteRange> ranges;
            std::size_t primary = 0;
            bool moved = false;
            const std::uint32_t primaryId = sels.Primary().id;
            for (const Selection& s : sels.All())
            {
                ByteOffset anchor = s.anchor, head = s.head;
                const std::uint32_t row = rope.OffsetToPoint(head).row;
                if (display.IsHidden(row))
                {
                    std::uint32_t header = row;
                    for (const FoldRange& r : folded)
                        if (row > r.headerRow && row <= r.lastRow) header = std::min(header, r.headerRow);
                    anchor = head = rope.LineEnd(header);
                    moved = true;
                }
                if (s.id == primaryId) primary = ranges.size();
                ranges.push_back({ anchor, head });
            }
            if (moved) AssignSelections(cmd, ranges, primary);
            return moved;
        }

        bool FoldAtCursors(FoldModel& folds, DisplayMap& display, TextCommands& cmd, std::uint32_t tabSize)
        {
            const Rope& rope = cmd.Buffer().Text();
            const SelectionSet& sels = cmd.Selections();
            std::vector<std::uint32_t> headers;
            for (const Selection& s : sels.All())
                if (const std::optional<std::uint32_t> h = InnermostFoldHeader(folds, rope, rope.OffsetToPoint(s.head).row, tabSize))
                    headers.push_back(*h);
            std::sort(headers.begin(), headers.end());
            headers.erase(std::unique(headers.begin(), headers.end()), headers.end());
            bool changed = false;
            for (const std::uint32_t h : headers)
                if (!folds.IsFoldedAt(rope, h))
                    if (const std::optional<FoldRange> r = folds.FoldableAt(rope, h, tabSize); r && folds.Fold(rope, *r, SourceAt(folds, h)))
                        changed = true;
            if (!changed) return false;
            SyncDisplay(folds, display, rope);
            MoveCaretsOutOfFolds(folds, display, cmd);
            return true;
        }

        bool FoldAll(FoldModel& folds, DisplayMap& display, TextCommands& cmd, std::uint32_t tabSize)
        {
            const Rope& rope = cmd.Buffer().Text();
            // Every header: indentation regions plus marker regions (FoldableAt prefers the marker on a shared row).
            std::vector<std::uint32_t> headers;
            for (const FoldRange& r : FoldModel::IndentRegions(rope, tabSize)) headers.push_back(r.headerRow);
            for (const MarkerFold& m : folds.MarkerFolds()) headers.push_back(m.beginRow);
            std::sort(headers.begin(), headers.end());
            headers.erase(std::unique(headers.begin(), headers.end()), headers.end());
            bool changed = false;
            for (const std::uint32_t h : headers)
                if (!folds.IsFoldedAt(rope, h))
                    if (const std::optional<FoldRange> r = folds.FoldableAt(rope, h, tabSize); r && folds.Fold(rope, *r, SourceAt(folds, h)))
                        changed = true;
            if (!changed) return false;
            SyncDisplay(folds, display, rope);
            MoveCaretsOutOfFolds(folds, display, cmd);
            return true;
        }

        bool UnfoldAll(FoldModel& folds, DisplayMap& display, const Rope& rope)
        {
            if (folds.Folded(rope).empty()) return false;
            folds.UnfoldAll();
            SyncDisplay(folds, display, rope);
            return true;
        }

        bool UnfoldAtCursors(FoldModel& folds, DisplayMap& display, const SelectionSet& sels, const Rope& rope)
        {
            const std::vector<FoldRange> folded = folds.Folded(rope);
            bool changed = false;
            for (const Selection& s : sels.All())
            {
                const std::uint32_t a = rope.OffsetToPoint(std::min(s.anchor, s.head)).row;
                const std::uint32_t b = rope.OffsetToPoint(std::max(s.anchor, s.head)).row;
                for (const FoldRange& r : folded)
                    if (r.headerRow >= a && r.headerRow <= b && folds.Unfold(rope, r.headerRow)) changed = true;
            }
            if (changed) SyncDisplay(folds, display, rope);
            return changed;
        }

        bool ToggleFoldAt(FoldModel& folds, DisplayMap& display, const Rope& rope, std::uint32_t header, std::uint32_t tabSize)
        {
            bool changed = false;
            if (folds.IsFoldedAt(rope, header)) changed = folds.Unfold(rope, header);
            else if (const std::optional<FoldRange> r = folds.FoldableAt(rope, header, tabSize)) changed = folds.Fold(rope, *r, SourceAt(folds, header));
            if (changed) SyncDisplay(folds, display, rope);
            return changed;
        }

        bool RevealSelections(FoldModel& folds, DisplayMap& display, const SelectionSet& sels, const Rope& rope)
        {
            bool changed = false;
            for (const Selection& s : sels.All())
            {
                const std::uint32_t row = rope.OffsetToPoint(s.head).row;
                const std::vector<FoldRange> folded = folds.Folded(rope);   // the folds' current rows (the display may lag an edit)
                const bool hidden = std::any_of(folded.begin(), folded.end(),
                                                [&](const FoldRange& r) { return row > r.headerRow && row <= r.lastRow; });
                if (hidden && folds.Unfold(rope, row)) changed = true;      // Unfold(row): every fold hiding it
            }
            if (changed) SyncDisplay(folds, display, rope);
            return changed;
        }
    }
}
