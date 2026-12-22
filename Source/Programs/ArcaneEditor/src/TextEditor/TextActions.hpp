#pragma once

// The text document's keyboard verbs (text editor spec s7). The SHARED verbs
// reuse the editor's existing action ids -- edit.undo, edit.redo,
// edit.redoAlt, edit.cut, edit.copy, edit.paste, document.close and the new
// Global document.closeAlt (Ctrl+F4) -- answered by the focused text document
// through PressedInWindow (the Settings window's local-undo precedent), so
// rebinding Undo rebinds it everywhere. document.save stays the Document
// context's (Pressed, like every other document). TE4 adds the text.* rows
// (ActionContext::TextDocument) here.

#include "Input/EditorActions.hpp"
#include "TextEditor/TextActionTable.hpp"

namespace Arcane::Editor
{
    struct TextSharedVerbs
    {
        bool undo = false, redo = false, cut = false, copy = false, paste = false, close = false;
    };
    [[nodiscard]] TextSharedVerbs ReadTextSharedVerbs(const EditorActions& actions);

    // Whatever runs text.* rows: TextDocument (on its focused view), and spec 2's palette.
    class TextActionTarget
    {
    public:
        virtual ~TextActionTarget() = default;
        virtual void RunTextAction(TextAction action) = 0;
    };

    // Once per frame by the document whose view holds keyboard focus, after the view handled
    // its own input. Marks ActionContext::TextDocument active (so Ctrl+D shadows edit.duplicate
    // and Home shadows the viewport's Frame All, spec s7) and runs every row that fired --
    // motions and edits on key repeat (TextActionRow::repeats). Returns how many ran.
    int DispatchTextActions(EditorActions& actions, TextActionTarget& target);
}
