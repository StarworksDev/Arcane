#pragma once

// The display map (spec s3.6): buffer row <-> display row. v1 has one layer,
// folds: the union of the folds' hidden rows as merged runs with prefix sums,
// so either direction is O(log folds). Everything row-visual goes through it
// (drawing, scrolling, up/down, vim j/k/gj/gk, H M L, scrolloff, zj/zk); soft
// wrap becomes a second layer behind this interface (s12.3). Tab expansion
// stays a draw-time computation. Per view (spec s5.1).

#include <Arcane/Text/Core/FoldModel.hpp>
#include <Arcane/Modules/ArcaneTextApi.hpp>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace Arcane::Text
{
    class ARC_TEXT_API DisplayMap
    {
    public:
        struct HiddenRun
        {
            std::uint32_t first = 0, last = 0;   // inclusive buffer rows
        };

        // Folds may overlap, nest, or run past the end; empty ones are ignored.
        void SetFolds(std::span<const FoldRange> folds, std::uint32_t bufferRowCount);

        [[nodiscard]] std::uint32_t BufferRowCount() const noexcept { return m_rows; }
        [[nodiscard]] std::uint32_t DisplayRowCount() const noexcept { return m_rows - m_hiddenTotal; }
        [[nodiscard]] bool IsHidden(std::uint32_t bufferRow) const noexcept;
        [[nodiscard]] std::uint32_t BufferRowToDisplay(std::uint32_t bufferRow) const noexcept;   // hidden -> its header's display row
        [[nodiscard]] std::uint32_t DisplayRowToBuffer(std::uint32_t displayRow) const noexcept;  // clamped to the last display row
        [[nodiscard]] std::uint32_t VisibleAtOrBefore(std::uint32_t bufferRow) const noexcept;
        [[nodiscard]] std::optional<FoldRange> FoldAt(std::uint32_t headerRow) const noexcept;    // the run hidden right below headerRow
        [[nodiscard]] std::span<const HiddenRun> HiddenRuns() const noexcept { return m_runs; }

    private:
        [[nodiscard]] std::size_t RunsStartingAtOrBefore(std::uint32_t row) const noexcept;

        std::vector<HiddenRun> m_runs;               // sorted, disjoint, non-adjacent
        std::vector<std::uint32_t> m_hiddenBefore;   // [i] = hidden rows in runs [0, i); runs + 1 entries
        std::vector<std::uint32_t> m_displayAfter;   // [i] = display row of the first visible row after run i
        std::uint32_t m_rows = 1;
        std::uint32_t m_hiddenTotal = 0;
    };
}
