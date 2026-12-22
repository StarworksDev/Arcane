#pragma once

// The find bar (text editor spec s5.2; TE4-11): docked at the top of the text
// document. Regex / case / whole word / in-selection toggles, "3 of 17",
// Enter / Shift+Enter next / previous, Alt+Enter every match -> a cursor
// (behind the maxCursors question), Replace / Replace All in replace mode.

#include "TextEditor/View/FindBarModel.hpp"

#include <cstdint>
#include <optional>

namespace Arcane::Editor
{
    struct FindBarUiState
    {
        bool focusQuery = false;     // focus the query field on the next draw (Ctrl+F, after Enter)
        bool focusReplace = false;
        bool queryWasActive = false;     // last frame: Escape closes the bar from a field that is typing
        bool replaceWasActive = false;
    };

    struct FindBarDrawResult
    {
        bool closeRequested = false;
    };

    FindBarDrawResult DrawFindBar(FindBarModel& model, const FindBarFrame& frame, FindBarUiState& ui);

    // The "Create cursors?" modal (spec s3.2). nullopt while unanswered; true / false once answered.
    std::optional<bool> DrawCursorConfirmModal(bool pending, std::uint64_t count, std::uint32_t maxCursors);
}
