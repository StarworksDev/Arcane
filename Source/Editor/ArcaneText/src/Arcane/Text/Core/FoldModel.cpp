#include <Arcane/Text/Core/FoldModel.hpp>

#include <algorithm>
#include <string>

namespace Arcane::Text
{
    namespace
    {
        void LineText(const Rope& text, std::uint32_t row, std::string& out)
        {
            text.CopyTo({ text.LineStart(row), text.LineEnd(row) }, out);
        }
    }

    std::uint32_t FoldModel::IndentColumns(std::string_view line, std::uint32_t tabSize) noexcept
    {
        const std::uint32_t tab = std::max(tabSize, 1u);
        std::uint32_t col = 0;
        for (const char c : line)
        {
            if (c == ' ') ++col;
            else if (c == '\t') col = (col / tab + 1) * tab;
            else break;
        }
        return col;
    }

    bool FoldModel::IsBlank(std::string_view line) noexcept
    {
        return line.find_first_not_of(" \t") == std::string_view::npos;
    }

    std::optional<FoldRange> FoldModel::IndentRegionAt(const Rope& text, std::uint32_t row, std::uint32_t tabSize)
    {
        const std::uint32_t rows = text.LineCount();
        if (row + 1 >= rows) return std::nullopt;
        std::string line;
        LineText(text, row, line);
        if (IsBlank(line)) return std::nullopt;
        const std::uint32_t base = IndentColumns(line, tabSize);
        std::optional<std::uint32_t> last;
        for (std::uint32_t r = row + 1; r < rows; ++r)
        {
            LineText(text, r, line);
            if (IsBlank(line)) continue;
            if (IndentColumns(line, tabSize) <= base) break;
            last = r;
        }
        if (!last) return std::nullopt;
        return FoldRange{ row, *last };
    }

    std::vector<FoldRange> FoldModel::IndentRegions(const Rope& text, std::uint32_t tabSize)
    {
        // One pass with a stack of open headers. A header closes at the first
        // later non-blank row indented no more than it; its region ends at the
        // last non-blank row before that, and exists only past the header itself.
        struct Open { std::uint32_t row; std::uint32_t indent; };
        std::vector<Open> open;
        std::vector<FoldRange> out;
        std::optional<std::uint32_t> prevNonBlank;
        std::string line;
        const auto close = [&](const Open& h) {
            if (prevNonBlank && *prevNonBlank > h.row) out.push_back({ h.row, *prevNonBlank });
        };
        for (std::uint32_t r = 0; r < text.LineCount(); ++r)
        {
            LineText(text, r, line);
            if (IsBlank(line)) continue;
            const std::uint32_t indent = IndentColumns(line, tabSize);
            while (!open.empty() && open.back().indent >= indent)
            {
                close(open.back());
                open.pop_back();
            }
            open.push_back({ r, indent });
            prevNonBlank = r;
        }
        while (!open.empty())
        {
            close(open.back());
            open.pop_back();
        }
        std::sort(out.begin(), out.end(), [](const FoldRange& a, const FoldRange& b) { return a.headerRow < b.headerRow; });
        return out;
    }

    std::optional<FoldRange> FoldModel::Resolve(const Rope& text, const Entry& e)
    {
        const std::uint32_t header = text.OffsetToPoint(e.header.offset).row;
        const std::uint32_t last = text.OffsetToPoint(e.last.offset).row;
        if (last <= header) return std::nullopt;
        return FoldRange{ header, last };
    }

    std::optional<FoldRange> FoldModel::FoldableAt(const Rope& text, std::uint32_t row, std::uint32_t tabSize) const
    {
        if (const std::optional<std::uint32_t> end = MarkerFoldEnd(row); end && *end > row && *end < text.LineCount())
            return FoldRange{ row, *end };   // explicit markers first (spec s4.6)
        return IndentRegionAt(text, row, tabSize);
    }

    void FoldModel::SetMarkerFolds(std::vector<MarkerFold> folds)
    {
        std::sort(folds.begin(), folds.end(), [](const MarkerFold& a, const MarkerFold& b) { return a.beginRow < b.beginRow; });
        m_markerFolds = std::move(folds);
    }

    std::optional<std::uint32_t> FoldModel::MarkerFoldEnd(std::uint32_t row) const
    {
        const auto it = std::lower_bound(m_markerFolds.begin(), m_markerFolds.end(), row,
                                         [](const MarkerFold& f, std::uint32_t r) { return f.beginRow < r; });
        if (it == m_markerFolds.end() || it->beginRow != row) return std::nullopt;
        return it->endRow;
    }

    bool FoldModel::Fold(const Rope& text, FoldRange range, FoldSource source)
    {
        return Fold(text, range, source, FoldReplace::AnySource);
    }

    bool FoldModel::Fold(const Rope& text, FoldRange range, FoldSource source, FoldReplace replace)
    {
        if (range.lastRow <= range.headerRow || range.lastRow >= text.LineCount()) return false;
        const auto sameHeader = [&](const Entry& e) {
            const auto r = Resolve(text, e);
            return r && r->headerRow == range.headerRow;
        };
        if (replace == FoldReplace::SameSource &&
            std::any_of(m_folds.begin(), m_folds.end(), [&](const Entry& e) { return e.source != source && sameHeader(e); }))
            return false;   // another source holds the header: keep it (a marker re-fold never clobbers a manual fold)
        std::erase_if(m_folds, sameHeader);
        m_folds.push_back({ { text.LineEnd(range.headerRow), Bias::Left }, { text.LineEnd(range.lastRow), Bias::Left }, source });
        return true;
    }

    std::size_t FoldModel::UnfoldSource(FoldSource source) noexcept
    {
        return static_cast<std::size_t>(std::erase_if(m_folds, [source](const Entry& e) { return e.source == source; }));
    }

    bool FoldModel::Unfold(const Rope& text, std::uint32_t row)
    {
        const std::size_t before = m_folds.size();
        std::erase_if(m_folds, [&](const Entry& e) {
            const auto r = Resolve(text, e);
            return r && (r->headerRow == row || (row > r->headerRow && row <= r->lastRow));
        });
        return m_folds.size() != before;
    }

    bool FoldModel::UnfoldInnermost(const Rope& text, std::uint32_t row)
    {
        // Folds nest by header: the innermost fold at a row is the one with the
        // largest header that still heads or hides it (ties: the smaller region).
        std::optional<std::size_t> best;
        FoldRange bestRange;
        for (std::size_t i = 0; i < m_folds.size(); ++i)
        {
            const auto r = Resolve(text, m_folds[i]);
            if (!r || row < r->headerRow || row > r->lastRow) continue;
            if (!best || r->headerRow > bestRange.headerRow ||
                (r->headerRow == bestRange.headerRow && r->lastRow < bestRange.lastRow))
            {
                best = i;
                bestRange = *r;
            }
        }
        if (!best) return false;
        m_folds.erase(m_folds.begin() + static_cast<std::ptrdiff_t>(*best));
        return true;
    }

    bool FoldModel::IsFoldedAt(const Rope& text, std::uint32_t headerRow) const
    {
        return std::any_of(m_folds.begin(), m_folds.end(), [&](const Entry& e) {
            const auto r = Resolve(text, e);
            return r && r->headerRow == headerRow;
        });
    }

    std::vector<FoldRange> FoldModel::Folded(const Rope& text) const
    {
        std::vector<FoldRange> out;
        out.reserve(m_folds.size());
        for (const Entry& e : m_folds)
            if (const auto r = Resolve(text, e)) out.push_back(*r);
        std::sort(out.begin(), out.end(), [](const FoldRange& a, const FoldRange& b) {
            return a.headerRow != b.headerRow ? a.headerRow < b.headerRow : a.lastRow > b.lastRow;
        });
        out.erase(std::unique(out.begin(), out.end(), [](const FoldRange& a, const FoldRange& b) { return a.headerRow == b.headerRow; }),
                  out.end());   // edits can resolve two folds onto one header: keep the larger
        return out;
    }

    void FoldModel::OnEdits(std::span<const EditShift> edits)
    {
        if (edits.empty() || m_folds.empty()) return;
        const EditShiftMap map(edits);
        for (Entry& e : m_folds)
        {
            e.header.offset = map.Map(e.header.offset, e.header.bias);
            e.last.offset = map.Map(e.last.offset, e.last.bias);
        }
    }

    void FoldModel::Prune(const Rope& text)
    {
        std::erase_if(m_folds, [&](const Entry& e) { return !Resolve(text, e).has_value(); });
    }
}
