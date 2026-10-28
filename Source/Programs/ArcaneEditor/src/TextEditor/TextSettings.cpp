#include "TextEditor/TextSettings.hpp"

#include <Arcane/Config/Settings.hpp>
#include <Arcane/Reflection.hpp>

namespace Arcane::Editor
{
    ARC_REFLECT_TYPE(TextSettings)
        ARC_REFLECT_TYPE_ATTR(Settings, "editor.text", SettingScope::PreferencesMachine, ApplyMode::Live, Audience::Editor,
                             "Text Editor")
        ARC_REFLECT_FIELD(TextSettings, undoGroupMs)
            ARC_REFLECT_ATTR(DisplayName, "Undo grouping") ARC_REFLECT_ATTR(Category, "Undo")
            ARC_REFLECT_ATTR(Range, 0.0, 5000.0)
            ARC_REFLECT_ATTR(Keywords, "undo merge typing milliseconds group coalesce keystroke")
            ARC_REFLECT_ATTR(Tooltip, "Typing that continues within this many milliseconds joins the previous undo step. "
                                      "Moving the cursor, saving or switching between typing and deleting always starts "
                                      "a new step. 0 makes every keystroke its own step.")
        ARC_REFLECT_FIELD(TextSettings, undoMemoryMB)
            ARC_REFLECT_ATTR(DisplayName, "Undo memory per document") ARC_REFLECT_ATTR(Category, "Undo")
            ARC_REFLECT_ATTR(Range, 1.0, 4096.0) ARC_REFLECT_ATTR(Flags, CVarFlags::Dev)
            ARC_REFLECT_ATTR(Keywords, "undo history limit budget megabytes memory cap")
            ARC_REFLECT_ATTR(Tooltip, "Megabytes of undo history each text document keeps. When it fills, the oldest "
                                      "steps are dropped first.")
        ARC_REFLECT_FIELD(TextSettings, defaultLineEnding)
            ARC_REFLECT_ATTR(DisplayName, "Default line ending") ARC_REFLECT_ATTR(Category, "Files")
            ARC_REFLECT_ATTR(Scope, SettingScope::PreferencesProject)
            ARC_REFLECT_ATTR(Keywords, "eol crlf lf newline line endings windows unix")
            ARC_REFLECT_ATTR(Tooltip, "The line ending used by a file that has none yet (a new or one-line file). Files "
                                      "that already have line endings keep them, line by line.")
        ARC_REFLECT_FIELD(TextSettings, tabSize)
            ARC_REFLECT_ATTR(DisplayName, "Tab size") ARC_REFLECT_ATTR(Category, "Indentation")
            ARC_REFLECT_ATTR(Scope, SettingScope::PreferencesProject) ARC_REFLECT_ATTR(Range, 1.0, 16.0)
            ARC_REFLECT_ATTR(Keywords, "tab width indent columns shiftwidth tabstop")
            ARC_REFLECT_ATTR(Tooltip, "How many columns a tab character spans, and how wide one indent step is. Vim's "
                                      "shift commands use it too.")
        ARC_REFLECT_FIELD(TextSettings, insertSpaces)
            ARC_REFLECT_ATTR(DisplayName, "Indent with spaces") ARC_REFLECT_ATTR(Category, "Indentation")
            ARC_REFLECT_ATTR(Scope, SettingScope::PreferencesProject)
            ARC_REFLECT_ATTR(Keywords, "tabs spaces soft tabs expandtab indent")
            ARC_REFLECT_ATTR(Tooltip, "Tab and indent insert spaces up to the next tab stop instead of a tab character, "
                                      "and Backspace in leading spaces removes one indent step.")
        ARC_REFLECT_FIELD(TextSettings, autoIndent)
            ARC_REFLECT_ATTR(DisplayName, "Auto indent") ARC_REFLECT_ATTR(Category, "Indentation")
            ARC_REFLECT_ATTR(Keywords, "enter newline keep indentation autoindent")
            ARC_REFLECT_ATTR(Tooltip, "Enter starts the new line with the current line's indentation.")
        ARC_REFLECT_FIELD(TextSettings, maxCursors)
            ARC_REFLECT_ATTR(DisplayName, "Cursor limit") ARC_REFLECT_ATTR(Category, "Multiple cursors")
            ARC_REFLECT_ATTR(Range, 2.0, 1000000.0) ARC_REFLECT_ATTR(Flags, CVarFlags::Dev)
            ARC_REFLECT_ATTR(Keywords, "multi cursor selections limit select all matches split lines confirm")
            ARC_REFLECT_ATTR(Tooltip, "A command that would create more cursors than this (select all matches, split "
                                      "into lines, find matches to cursors) asks before doing it.")
    ARC_END_REFLECT_TYPE()

    ARC_SETTINGS(TextSettings);
}
