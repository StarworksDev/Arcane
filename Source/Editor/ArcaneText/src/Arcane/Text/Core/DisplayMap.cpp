#include <Arcane/Text/Core/DisplayMap.hpp>

#include <algorithm>

namespace Arcane::Text
{
    void DisplayMap::SetFolds(std::span<const FoldRange> folds, std::uint32_t bufferRowCount)
    {
        m_rows = std::max(bufferRowCount, 1u);
        m_runs.clear();
        for (const FoldRange& f : folds)
        {
            if (f.lastRow <= f.headerRow || f.headerRow + 1 >= m_rows) continue;
            m_runs.push_back({ f.headerRow + 1, std::min(f.lastRow, m_rows - 1) });
        }
        std::sort(m_runs.begin(), m_runs.end(), [](const HiddenRun& a, const HiddenRun& b) { return a.first < b.first; });
        std::vector<HiddenRun> merged;
        for (const HiddenRun& r : m_runs)
        {
            if (!merged.empty() && r.first <= merged.back().last + 1) merged.back().last = std::max(merged.back().last, r.last);
            else merged.push_back(r);
        }
        m_runs = std::move(merged);
        m_hiddenBefore.assign(m_runs.size() + 1, 0);
        m_displayAfter.assign(m_runs.size(), 0);
        for (std::size_t i = 0; i < m_runs.size(); ++i)
        {
            m_hiddenBefore[i + 1] = m_hiddenBefore[i] + (m_runs[i].last - m_runs[i].first + 1);
            m_displayAfter[i] = m_runs[i].first - m_hiddenBefore[i];
        }
        m_hiddenTotal = m_hiddenBefore.back();
    }

    std::size_t DisplayMap::RunsStartingAtOrBefore(std::uint32_t row) const noexcept
    {
        return static_cast<std::size_t>(std::upper_bound(m_runs.begin(), m_runs.end(), row,
                                                         [](std::uint32_t r, const HiddenRun& run) { return r < run.first; })
                                        - m_runs.begin());
    }

    bool DisplayMap::IsHidden(std::uint32_t row) const noexcept
    {
        const std::size_t k = RunsStartingAtOrBefore(row);
        return k > 0 && row <= m_runs[k - 1].last;
    }

    std::uint32_t DisplayMap::VisibleAtOrBefore(std::uint32_t row) const noexcept
    {
        row = std::min(row, m_rows - 1);
        const std::size_t k = RunsStartingAtOrBefore(row);
        if (k > 0 && row <= m_runs[k - 1].last) return m_runs[k - 1].first - 1;   // a run never starts at row 0
        return row;
    }

    std::uint32_t DisplayMap::BufferRowToDisplay(std::uint32_t row) const noexcept
    {
        const std::uint32_t visible = VisibleAtOrBefore(row);
        return visible - m_hiddenBefore[RunsStartingAtOrBefore(visible)];   // runs before a visible row end before it
    }

    std::uint32_t DisplayMap::DisplayRowToBuffer(std::uint32_t displayRow) const noexcept
    {
        displayRow = std::min(displayRow, DisplayRowCount() - 1);
        const auto k = static_cast<std::size_t>(std::upper_bound(m_displayAfter.begin(), m_displayAfter.end(), displayRow)
                                                - m_displayAfter.begin());
        return displayRow + m_hiddenBefore[k];
    }

    std::optional<FoldRange> DisplayMap::FoldAt(std::uint32_t headerRow) const noexcept
    {
        const std::size_t k = RunsStartingAtOrBefore(headerRow + 1);
        if (k > 0 && m_runs[k - 1].first == headerRow + 1) return FoldRange{ headerRow, m_runs[k - 1].last };
        return std::nullopt;
    }
}
