#include <Arcane/Text/Syntax/FoldMarkers.hpp>

#include <algorithm>

namespace Arcane::Text
{
    std::vector<MarkerFold> ComputeMarkerFolds(std::uint32_t rowCount, const TokenLookup& tokens)
    {
        std::vector<MarkerFold> out;
        std::vector<std::uint32_t> open;
        for (std::uint32_t row = 0; row < rowCount; ++row)
        {
            const LineTokens* t = tokens(row);
            if (!t) continue;
            if (t->foldMarker == FoldMarker::Begin) open.push_back(row);
            else if (t->foldMarker == FoldMarker::End && !open.empty())
            {
                out.push_back({ open.back(), row });
                open.pop_back();
            }
        }
        std::sort(out.begin(), out.end(), [](const MarkerFold& a, const MarkerFold& b) { return a.beginRow < b.beginRow; });
        return out;
    }

    bool RefreshMarkerFolds(FoldModel& folds, const HighlightCache& cache, std::uint64_t& seenGeneration)
    {
        if (cache.ContentGeneration() == seenGeneration) return false;
        seenGeneration = cache.ContentGeneration();
        const GrammarSnapshot& g = cache.Grammar();
        if (!g || !g->Rules().FoldBegin())
        {
            if (folds.MarkerFolds().empty()) return false;
            folds.SetMarkerFolds({});
            return true;
        }
        folds.SetMarkerFolds(ComputeMarkerFolds(cache.RowCount(), [&cache](std::uint32_t r) { return cache.Peek(r); }));
        return true;
    }
}
