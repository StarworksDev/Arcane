#include "Input/EditorActionTable.hpp"

#include "TextEditor/TextActionTable.hpp"

namespace Arcane::Editor
{
    void RegisterEditorActions(EditorActions& actions)
    {
        for (const EditorActionDesc& d : kEditorActionTable)
            actions.Register(d);
        // TE4-2 (text editor spec s7 item 2): the text document's rows, after
        // the editor's own (registration order is the Shortcuts page's order).
        for (const TextActionRow& row : kTextActionTable)
            actions.Register(row.desc);
    }
}
