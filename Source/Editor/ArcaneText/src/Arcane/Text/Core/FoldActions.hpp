#pragma once

// Fold commands (text editor spec s3.6, s4.6; TE4-12): the keyboard and the
// gutter fold through the view's FoldModel + DisplayMap (folds are per view,
// spec s5.1). A caret never stays in hidden rows: folding moves it to the
// header's line end; landing in a fold (goto, find, bookmark) unfolds it.

#include <Arcane/Modules/ArcaneTextApi.hpp>
#include <Arcane/Text/Core/DisplayMap.hpp>
#include <Arcane/Text/Core/FoldModel.hpp>
#include <Arcane/Text/Core/Selection.hpp>
#include <Arcane/Text/Core/TextCommands.hpp>

#include <cstdint>
#include <optional>

namespace Arcane::Text
{
    // "Is this row foldable" is FoldModel::FoldableAt(rope, row, tabSize) (marker first, then indentation).
    // The header of the innermost foldable region containing `row` (a header row is in its own region).
    [[nodiscard]] ARC_TEXT_API std::optional<std::uint32_t> InnermostFoldHeader(const FoldModel& folds, const Rope& rope, std::uint32_t row, std::uint32_t tabSize);
    // display.SetFolds(folds.Folded(rope), rope.LineCount()).
    ARC_TEXT_API void SyncDisplay(const FoldModel& folds, DisplayMap& display, const Rope& rope);

    namespace FoldCommands
    {
        // The two that fold around carets move each caret out of the new folds THROUGH `cmd` (spec s2.1);
        // the rope is cmd.Buffer().Text().
        ARC_TEXT_API bool FoldAtCursors(FoldModel& folds, DisplayMap& display, TextCommands& cmd, std::uint32_t tabSize);                      // text.fold
        ARC_TEXT_API bool UnfoldAtCursors(FoldModel& folds, DisplayMap& display, const SelectionSet& sels, const Rope& rope);                  // text.unfold
        ARC_TEXT_API bool ToggleFoldAt(FoldModel& folds, DisplayMap& display, const Rope& rope, std::uint32_t header, std::uint32_t tabSize); // a gutter arrow
        ARC_TEXT_API bool RevealSelections(FoldModel& folds, DisplayMap& display, const SelectionSet& sels, const Rope& rope);
        ARC_TEXT_API bool FoldAll(FoldModel& folds, DisplayMap& display, TextCommands& cmd, std::uint32_t tabSize);                            // vim zM
        ARC_TEXT_API bool UnfoldAll(FoldModel& folds, DisplayMap& display, const Rope& rope);                                                // vim zR
        // Moves every caret that sits in a hidden row to the line end of the outermost folded header hiding it
        // (through `cmd`); false when none was hidden. `display` must already be synced to the folds.
        // The gutter arrow calls it after a toggle (ToggleFoldAt has no TextCommands).
        ARC_TEXT_API bool MoveCaretsOutOfFolds(const FoldModel& folds, const DisplayMap& display, TextCommands& cmd);
    }
}
