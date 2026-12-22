#include "TextEditor/TextActions.hpp"

namespace Arcane::Editor
{
    TextSharedVerbs ReadTextSharedVerbs(const EditorActions& a)
    {
        TextSharedVerbs v;
        v.undo  = a.PressedInWindow("edit.undo");
        v.redo  = a.PressedInWindow("edit.redo") || a.PressedInWindow("edit.redoAlt");
        v.cut   = a.PressedInWindow("edit.cut");
        v.copy  = a.PressedInWindow("edit.copy");
        v.paste = a.PressedInWindow("edit.paste");
        v.close = a.PressedInWindow("document.close") || a.PressedInWindow("document.closeAlt");
        return v;
    }

    int DispatchTextActions(EditorActions& actions, TextActionTarget& target)
    {
        actions.MarkContextActive(ActionContext::TextDocument);
        int ran = 0;
        for (const TextActionRow& row : kTextActionTable)
        {
            const bool fired = row.repeats ? actions.PressedRepeat(row.desc.id) : actions.Pressed(row.desc.id);
            if (!fired) continue;
            target.RunTextAction(row.action);
            ++ran;
        }
        return ran;
    }
}
