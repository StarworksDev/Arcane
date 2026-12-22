#pragma once

// The text document's own keyboard actions (text editor spec s7 item 2,
// TE4-2): rows under ActionContext::TextDocument, registered right after the
// editor's table (RegisterEditorActions), so they are on the Shortcuts page,
// rebindable, conflict-checked, and listed by spec 2's palette for free. The
// spec's chords are used verbatim; where it lists a command without one, the
// Sublime / VS Code chord is used; Convert Line Endings ships unbound. Toggle
// Follow is TE6's row (TE6-4). TextAction is the table index
// (DispatchTextActions, TE4-24).
// `repeats`: the row fires on key repeat (motions, edits), not only on press.

#include "Input/EditorActions.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>

namespace Arcane::Editor
{
    enum class TextAction : std::uint8_t
    {
        WordLeft, WordRight, SelectWordLeft, SelectWordRight,
        LineStart, LineEnd, SelectLineStart, SelectLineEnd,
        DocumentStart, DocumentEnd, SelectDocumentStart, SelectDocumentEnd,
        PageUp, PageDown, SelectPageUp, SelectPageDown,
        AddNextMatch, SelectAllMatches, SplitSelectionIntoLines, AddCursorAbove, AddCursorBelow,
        ColumnSelectUp, ColumnSelectDown, ColumnSelectLeft, ColumnSelectRight,
        SelectLine, ExpandSelectionToBrackets, DuplicateLine, DeleteLine, MoveLineUp, MoveLineDown,
        Indent, Outdent, IndentAlt, OutdentAlt, ToggleLineComment, ToggleBlockComment, JoinLines,
        Find, Replace, FindNext, FindPrevious, GoToLine, Fold, Unfold, GoToMatchingBracket,
        ToggleBookmark, NextBookmark, PreviousBookmark, ZoomIn, ZoomOut, ZoomReset, ConvertLineEndings,
        Count
    };

    struct TextActionRow
    {
        EditorActionDesc desc;
        TextAction action;
        bool repeats;
    };

    namespace Detail
    {
        constexpr TextActionRow TextRow(std::string_view id, std::string_view name, std::string_view chord, TextAction a, bool repeats)
        {
            return TextActionRow{ EditorActionDesc{ id, name, ActionContext::TextDocument, chord }, a, repeats };
        }
    }

    inline constexpr auto kTextActionTable = std::to_array<TextActionRow>({
        Detail::TextRow("text.wordLeft",                  "Word Left",                    "Ctrl+Left",            TextAction::WordLeft, true),
        Detail::TextRow("text.wordRight",                 "Word Right",                   "Ctrl+Right",           TextAction::WordRight, true),
        Detail::TextRow("text.selectWordLeft",            "Select Word Left",             "Ctrl+Shift+Left",      TextAction::SelectWordLeft, true),
        Detail::TextRow("text.selectWordRight",           "Select Word Right",            "Ctrl+Shift+Right",     TextAction::SelectWordRight, true),
        Detail::TextRow("text.lineStart",                 "Line Start",                   "Home",                 TextAction::LineStart, true),
        Detail::TextRow("text.lineEnd",                   "Line End",                     "End",                  TextAction::LineEnd, true),
        Detail::TextRow("text.selectLineStart",           "Select to Line Start",         "Shift+Home",           TextAction::SelectLineStart, true),
        Detail::TextRow("text.selectLineEnd",             "Select to Line End",           "Shift+End",            TextAction::SelectLineEnd, true),
        Detail::TextRow("text.documentStart",             "Document Start",               "Ctrl+Home",            TextAction::DocumentStart, false),
        Detail::TextRow("text.documentEnd",               "Document End",                 "Ctrl+End",             TextAction::DocumentEnd, false),
        Detail::TextRow("text.selectDocumentStart",       "Select to Document Start",     "Ctrl+Shift+Home",      TextAction::SelectDocumentStart, false),
        Detail::TextRow("text.selectDocumentEnd",         "Select to Document End",       "Ctrl+Shift+End",       TextAction::SelectDocumentEnd, false),
        Detail::TextRow("text.pageUp",                    "Page Up",                      "PageUp",               TextAction::PageUp, true),
        Detail::TextRow("text.pageDown",                  "Page Down",                    "PageDown",             TextAction::PageDown, true),
        Detail::TextRow("text.selectPageUp",              "Select Page Up",               "Shift+PageUp",         TextAction::SelectPageUp, true),
        Detail::TextRow("text.selectPageDown",            "Select Page Down",             "Shift+PageDown",       TextAction::SelectPageDown, true),
        Detail::TextRow("text.addNextMatch",              "Add Next Match",               "Ctrl+D",               TextAction::AddNextMatch, true),
        Detail::TextRow("text.selectAllMatches",          "Select All Matches",           "Alt+F3",               TextAction::SelectAllMatches, false),
        Detail::TextRow("text.splitSelectionIntoLines",   "Split Selection into Lines",   "Ctrl+Shift+L",         TextAction::SplitSelectionIntoLines, false),
        Detail::TextRow("text.addCursorAbove",            "Add Cursor Above",             "Ctrl+Alt+Up",          TextAction::AddCursorAbove, true),
        Detail::TextRow("text.addCursorBelow",            "Add Cursor Below",             "Ctrl+Alt+Down",        TextAction::AddCursorBelow, true),
        Detail::TextRow("text.columnSelectUp",            "Column Select Up",             "Ctrl+Shift+Alt+Up",    TextAction::ColumnSelectUp, true),
        Detail::TextRow("text.columnSelectDown",          "Column Select Down",           "Ctrl+Shift+Alt+Down",  TextAction::ColumnSelectDown, true),
        Detail::TextRow("text.columnSelectLeft",          "Column Select Left",           "Ctrl+Shift+Alt+Left",  TextAction::ColumnSelectLeft, true),
        Detail::TextRow("text.columnSelectRight",         "Column Select Right",          "Ctrl+Shift+Alt+Right", TextAction::ColumnSelectRight, true),
        Detail::TextRow("text.selectLine",                "Select Line",                  "Ctrl+L",               TextAction::SelectLine, true),
        Detail::TextRow("text.expandSelectionToBrackets", "Expand Selection to Brackets", "Ctrl+Shift+M",         TextAction::ExpandSelectionToBrackets, true),
        Detail::TextRow("text.duplicateLine",             "Duplicate Line",               "Ctrl+Shift+D",         TextAction::DuplicateLine, true),
        Detail::TextRow("text.deleteLine",                "Delete Line",                  "Ctrl+Shift+K",         TextAction::DeleteLine, true),
        Detail::TextRow("text.moveLineUp",                "Move Line Up",                 "Alt+Up",               TextAction::MoveLineUp, true),
        Detail::TextRow("text.moveLineDown",              "Move Line Down",               "Alt+Down",             TextAction::MoveLineDown, true),
        Detail::TextRow("text.indent",                    "Indent",                       "Tab",                  TextAction::Indent, true),
        Detail::TextRow("text.outdent",                   "Outdent",                      "Shift+Tab",            TextAction::Outdent, true),
        Detail::TextRow("text.indentAlt",                 "Indent (alternate)",           "Ctrl+]",               TextAction::IndentAlt, true),
        Detail::TextRow("text.outdentAlt",                "Outdent (alternate)",          "Ctrl+[",               TextAction::OutdentAlt, true),
        Detail::TextRow("text.toggleLineComment",         "Toggle Line Comment",          "Ctrl+/",               TextAction::ToggleLineComment, false),
        Detail::TextRow("text.toggleBlockComment",        "Toggle Block Comment",         "Ctrl+Shift+/",         TextAction::ToggleBlockComment, false),
        Detail::TextRow("text.joinLines",                 "Join Lines",                   "Ctrl+J",               TextAction::JoinLines, true),
        Detail::TextRow("text.find",                      "Find",                         "Ctrl+F",               TextAction::Find, false),
        Detail::TextRow("text.replace",                   "Replace",                      "Ctrl+H",               TextAction::Replace, false),
        Detail::TextRow("text.findNext",                  "Find Next",                    "F3",                   TextAction::FindNext, true),
        Detail::TextRow("text.findPrevious",              "Find Previous",                "Shift+F3",             TextAction::FindPrevious, true),
        Detail::TextRow("text.goToLine",                  "Go to Line",                   "Ctrl+G",               TextAction::GoToLine, false),
        Detail::TextRow("text.fold",                      "Fold",                         "Ctrl+Shift+[",         TextAction::Fold, false),
        Detail::TextRow("text.unfold",                    "Unfold",                       "Ctrl+Shift+]",         TextAction::Unfold, false),
        Detail::TextRow("text.goToMatchingBracket",       "Go to Matching Bracket",       "Ctrl+M",               TextAction::GoToMatchingBracket, false),
        Detail::TextRow("text.toggleBookmark",            "Toggle Bookmark",              "Ctrl+F2",              TextAction::ToggleBookmark, false),
        Detail::TextRow("text.nextBookmark",              "Next Bookmark",                "F2",                   TextAction::NextBookmark, true),
        Detail::TextRow("text.previousBookmark",          "Previous Bookmark",            "Shift+F2",             TextAction::PreviousBookmark, true),
        Detail::TextRow("text.zoomIn",                    "Zoom In",                      "Ctrl+=",               TextAction::ZoomIn, true),
        Detail::TextRow("text.zoomOut",                   "Zoom Out",                     "Ctrl+-",               TextAction::ZoomOut, true),
        Detail::TextRow("text.zoomReset",                 "Reset Zoom",                   "Ctrl+0",               TextAction::ZoomReset, false),
        Detail::TextRow("text.convertLineEndings",        "Normalize Line Endings",       "",                     TextAction::ConvertLineEndings, false),
    });

    [[nodiscard]] inline const TextActionRow* FindTextAction(TextAction a) noexcept
    {
        const auto i = static_cast<std::size_t>(a);
        return i < kTextActionTable.size() ? &kTextActionTable[i] : nullptr;
    }
}
