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

namespace Arcane::Editor
{
    struct TextSharedVerbs
    {
        bool undo = false, redo = false, cut = false, copy = false, paste = false, close = false;
    };
    [[nodiscard]] TextSharedVerbs ReadTextSharedVerbs(const EditorActions& actions);
}
