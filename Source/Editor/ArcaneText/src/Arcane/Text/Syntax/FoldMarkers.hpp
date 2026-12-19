#pragma once

// The grammar's foldMarkers -> FoldModel marker folds (spec s4.6).

#include <Arcane/Modules/ArcaneTextApi.hpp>
#include <Arcane/Text/Core/FoldModel.hpp>
#include <Arcane/Text/Syntax/Brackets.hpp>
#include <Arcane/Text/Syntax/HighlightCache.hpp>

#include <cstdint>
#include <vector>

namespace Arcane::Text
{
    [[nodiscard]] ARC_TEXT_API std::vector<MarkerFold> ComputeMarkerFolds(std::uint32_t rowCount, const TokenLookup& tokens);

    // Recomputes `folds`' marker folds from the cache's READY rows when the
    // cache's content changed since `seenGeneration`; true when it did. A
    // grammar without foldMarkers costs one comparison. TE4-12 calls it once
    // per frame per view (seenGeneration = TextModel::markerGeneration).
    // Only the marker REGIONS change (FoldModel::SetMarkerFolds): folded state
    // is never touched, so a manual fold on a marker header survives every
    // refresh. A caller that re-folds a marker region automatically uses
    // FoldModel::Fold(..., FoldSource::Marker, FoldReplace::SameSource).
    ARC_TEXT_API bool RefreshMarkerFolds(FoldModel& folds, const HighlightCache& cache, std::uint64_t& seenGeneration);
}
