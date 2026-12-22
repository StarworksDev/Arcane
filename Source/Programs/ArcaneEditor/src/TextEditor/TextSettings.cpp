#include "TextEditor/TextSettings.hpp"

#include <Arcane/Config/Settings.hpp>
#include <Arcane/Reflection.hpp>

#include <algorithm>
#include <cstdint>
#include <limits>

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
        ARC_REFLECT_FIELD(TextSettings, font)
            ARC_REFLECT_ATTR(DisplayName, "Font") ARC_REFLECT_ATTR(Category, "View") ARC_REFLECT_ATTR(Widget, "font")
            ARC_REFLECT_ATTR(Apply, ApplyMode::Restart)
            ARC_REFLECT_ATTR(Keywords, "typeface monospace family code text editor")
            ARC_REFLECT_ATTR(Tooltip, "The face text documents draw with. A family other than the Monospace font loads "
                                      "a second face when the editor starts.")
        ARC_REFLECT_FIELD(TextSettings, fontSize)
            ARC_REFLECT_ATTR(DisplayName, "Font size") ARC_REFLECT_ATTR(Category, "View")
            ARC_REFLECT_ATTR(Range, 6.0f, 72.0f)
            ARC_REFLECT_ATTR(Keywords, "text size zoom pixels points")
            ARC_REFLECT_ATTR(Tooltip, "Text size in pixels. Ctrl+mouse wheel zooms one document without changing this.")
        ARC_REFLECT_FIELD(TextSettings, lineNumbers)
            ARC_REFLECT_ATTR(DisplayName, "Line numbers") ARC_REFLECT_ATTR(Category, "View")
            ARC_REFLECT_ATTR(Keywords, "gutter relative hybrid absolute numbering")
            ARC_REFLECT_ATTR(Tooltip, "Gutter numbering: Absolute, Relative to the cursor, Hybrid (relative with the "
                                      "cursor's own line absolute), or Off.")
        ARC_REFLECT_FIELD(TextSettings, caretBlink)
            ARC_REFLECT_ATTR(DisplayName, "Blinking cursor") ARC_REFLECT_ATTR(Category, "View")
            ARC_REFLECT_ATTR(Keywords, "caret blink cursor animation")
            ARC_REFLECT_ATTR(Tooltip, "Blink the text cursor. Off keeps it solid.")
        ARC_REFLECT_FIELD(TextSettings, highlightCurrentLine)
            ARC_REFLECT_ATTR(DisplayName, "Highlight current line") ARC_REFLECT_ATTR(Category, "View")
            ARC_REFLECT_ATTR(Keywords, "current line background cursor row")
            ARC_REFLECT_ATTR(Tooltip, "Tint the background of the line the cursor is on.")
        ARC_REFLECT_FIELD(TextSettings, openMaxMB)
            ARC_REFLECT_ATTR(DisplayName, "Largest file opened (MB)") ARC_REFLECT_ATTR(Category, "Files")
            ARC_REFLECT_ATTR(Range, 1.0, 4096.0) ARC_REFLECT_ATTR(Flags, CVarFlags::Dev)
            ARC_REFLECT_ATTR(Keywords, "size limit large file log megabytes open externally")
            ARC_REFLECT_ATTR(Tooltip, "Files larger than this are not opened in the text editor; open them externally.")
        ARC_REFLECT_FIELD(TextSettings, recentWriteSeconds)
            ARC_REFLECT_ATTR(DisplayName, "Recent external write (s)") ARC_REFLECT_ATTR(Category, "Files")
            ARC_REFLECT_ATTR(Range, 0.0, 3600.0) ARC_REFLECT_ATTR(Flags, CVarFlags::Dev)
            ARC_REFLECT_ATTR(Keywords, "save writer orphan log overwrite in place replace")
            ARC_REFLECT_ATTR(Tooltip, "Saving a file another program wrote within this many seconds asks first whether "
                                      "to overwrite it in place, so a program still writing it is not detached.")
        ARC_REFLECT_FIELD(TextSettings, ensureFinalNewline)
            ARC_REFLECT_ATTR(DisplayName, "Ensure final newline") ARC_REFLECT_ATTR(Category, "Files")
            ARC_REFLECT_ATTR(Keywords, "save end of file newline eof")
            ARC_REFLECT_ATTR(Tooltip, "On save, add a line break at the end of the file when it has none.")
        ARC_REFLECT_FIELD(TextSettings, trimTrailingWhitespace)
            ARC_REFLECT_ATTR(DisplayName, "Trim trailing whitespace") ARC_REFLECT_ATTR(Category, "Files")
            ARC_REFLECT_ATTR(Keywords, "save spaces tabs end of line strip")
            ARC_REFLECT_ATTR(Tooltip, "On save, remove spaces and tabs at the end of every line.")
        ARC_REFLECT_FIELD(TextSettings, watchPollSeconds)
            ARC_REFLECT_ATTR(DisplayName, "Disk check interval (s)") ARC_REFLECT_ATTR(Category, "Files")
            ARC_REFLECT_ATTR(Range, 0.05, 60.0) ARC_REFLECT_ATTR(Flags, CVarFlags::Dev)
            ARC_REFLECT_ATTR(Keywords, "watch poll external change reload follow debounce")
            ARC_REFLECT_ATTR(Tooltip, "How often open text files are checked for changes on disk. Appended lines show on "
                                      "the next check; a rewrite is acted on once it settles (two checks agree, or it "
                                      "only grows), so a program mid-write is not read half-way.")
        ARC_REFLECT_FIELD(TextSettings, syntaxMaxMB)
            ARC_REFLECT_ATTR(DisplayName, "Syntax size limit (MB)") ARC_REFLECT_ATTR(Category, "Syntax")
            ARC_REFLECT_ATTR(Range, 1.0, 512.0) ARC_REFLECT_ATTR(Flags, CVarFlags::Dev)
            ARC_REFLECT_ATTR(Keywords, "highlight large file size threshold megabytes")
            ARC_REFLECT_ATTR(Tooltip, "Files larger than this stop highlighting with stateful grammars. Line-local "
                                      "grammars (logs, INI) keep highlighting at any size.")
        ARC_REFLECT_FIELD(TextSettings, longLineMaxBytes)
            ARC_REFLECT_ATTR(DisplayName, "Long line cap (bytes)") ARC_REFLECT_ATTR(Category, "Syntax")
            ARC_REFLECT_ATTR(Range, 1024.0, 16777216.0) ARC_REFLECT_ATTR(Flags, CVarFlags::Dev)
            ARC_REFLECT_ATTR(Keywords, "minified json tokenize cap resync")
            ARC_REFLECT_ATTR(Tooltip, "A line longer than this is highlighted only up to the cap; the rest draws plain "
                                      "and the next line starts from the grammar's root state.")
        ARC_REFLECT_FIELD(TextSettings, tokenizeLineBudgetUs)
            ARC_REFLECT_ATTR(DisplayName, "Per-line tokenize budget (us)") ARC_REFLECT_ATTR(Category, "Syntax")
            ARC_REFLECT_ATTR(Range, 50.0, 100000.0) ARC_REFLECT_ATTR(Flags, CVarFlags::Dev)
            ARC_REFLECT_ATTR(Keywords, "highlight time slice partial line stall")
            ARC_REFLECT_ATTR(Tooltip, "Wall time one line may take to tokenize before it is left partial and resumed "
                                      "later, so a pathological line never stalls the editor.")
        ARC_REFLECT_FIELD(TextSettings, highlightFrameBudgetMs)
            ARC_REFLECT_ATTR(DisplayName, "Highlight worker budget (ms/frame)") ARC_REFLECT_ATTR(Category, "Syntax")
            ARC_REFLECT_ATTR(Range, 1.0, 50.0) ARC_REFLECT_ATTR(Flags, CVarFlags::Dev)
            ARC_REFLECT_ATTR(Keywords, "background worker thread colour latency")
            ARC_REFLECT_ATTR(Tooltip, "Wall time per frame the background highlighter spends tokenizing toward the "
                                      "visible rows.")
        ARC_REFLECT_FIELD(TextSettings, syncCatchUpLines)
            ARC_REFLECT_ATTR(DisplayName, "Synchronous catch-up lines") ARC_REFLECT_ATTR(Category, "Syntax")
            ARC_REFLECT_ATTR(Range, 0.0, 10000.0) ARC_REFLECT_ATTR(Flags, CVarFlags::Dev)
            ARC_REFLECT_ATTR(Keywords, "ui thread highlight distance plain")
            ARC_REFLECT_ATTR(Tooltip, "How far below the last highlighted line a visible line may be for the editor "
                                      "to highlight it immediately; farther lines draw plain until the worker arrives.")
        ARC_REFLECT_FIELD(TextSettings, syncCatchUpBudgetUs)
            ARC_REFLECT_ATTR(DisplayName, "Synchronous catch-up budget (us)") ARC_REFLECT_ATTR(Category, "Syntax")
            ARC_REFLECT_ATTR(Range, 50.0, 16000.0) ARC_REFLECT_ATTR(Flags, CVarFlags::Dev)
            ARC_REFLECT_ATTR(Keywords, "ui thread highlight frame time")
            ARC_REFLECT_ATTR(Tooltip, "Wall time per frame the editor may spend highlighting visible lines itself.")
        ARC_REFLECT_FIELD(TextSettings, regexMatchLimit)
            ARC_REFLECT_ATTR(DisplayName, "Regex match limit") ARC_REFLECT_ATTR(Category, "Syntax")
            ARC_REFLECT_ATTR(Range, 1000.0, 100000000.0) ARC_REFLECT_ATTR(Flags, CVarFlags::Dev)
            ARC_REFLECT_ATTR(Keywords, "pcre2 backtracking catastrophic grammar find")
            ARC_REFLECT_ATTR(Tooltip, "PCRE2 match limit for grammar rules, find and vim search. A pattern that hits "
                                      "it is stopped and reported instead of hanging.")
        ARC_REFLECT_FIELD(TextSettings, regexDepthLimit)
            ARC_REFLECT_ATTR(DisplayName, "Regex depth limit") ARC_REFLECT_ATTR(Category, "Syntax")
            ARC_REFLECT_ATTR(Range, 100.0, 10000000.0) ARC_REFLECT_ATTR(Flags, CVarFlags::Dev)
            ARC_REFLECT_ATTR(Keywords, "pcre2 recursion backtracking interpreter")
            ARC_REFLECT_ATTR(Tooltip, "PCRE2 depth limit for patterns the JIT could not compile (JIT-compiled patterns "
                                      "are bounded by their stack instead).")
        ARC_REFLECT_FIELD(TextSettings, bracketScanMaxLines)
            ARC_REFLECT_ATTR(DisplayName, "Bracket scan lines") ARC_REFLECT_ATTR(Category, "Syntax")
            ARC_REFLECT_ATTR(Range, 100.0, 1000000.0) ARC_REFLECT_ATTR(Flags, CVarFlags::Dev)
            ARC_REFLECT_ATTR(Keywords, "matching bracket pair search distance")
            ARC_REFLECT_ATTR(Tooltip, "How many lines the matching-bracket search looks above and below the cursor.")
        ARC_REFLECT_FIELD(TextSettings, languageByExtension)
            ARC_REFLECT_ATTR(DisplayName, "Language by extension") ARC_REFLECT_ATTR(Category, "Syntax")
            ARC_REFLECT_ATTR(Keywords, "grammar picker file type association syntax language")
            ARC_REFLECT_ATTR(Tooltip, "Languages chosen in the status bar's language picker, remembered per file "
                                      "extension: .ext=Language;...")
        ARC_REFLECT_FIELD(TextSettings, searchCountSliceBytes)
            ARC_REFLECT_ATTR(DisplayName, "Match count slice (bytes)") ARC_REFLECT_ATTR(Category, "Search")
            ARC_REFLECT_ATTR(Range, 4096.0, 268435456.0) ARC_REFLECT_ATTR(Flags, CVarFlags::Dev)
            ARC_REFLECT_ATTR(Keywords, "find count total background worker slice latency large file")
            ARC_REFLECT_ATTR(Tooltip, "How many bytes the background match count scans before it lets a waiting Find "
                                      "Next, Replace All or select-all-matches run first. A slice always ends at a line "
                                      "break, so one very long line is a slice of its own.")
        ARC_REFLECT_FIELD(TextSettings, rulers)
            ARC_REFLECT_ATTR(DisplayName, "Rulers") ARC_REFLECT_ATTR(Category, "View")
            ARC_REFLECT_ATTR(Keywords, "column guide margin line length vertical 80 120")
            ARC_REFLECT_ATTR(Tooltip, "Columns that get a vertical ruler, comma-separated (\"80, 120\"). Empty = no rulers.")
        ARC_REFLECT_FIELD(TextSettings, renderWhitespace)
            ARC_REFLECT_ATTR(DisplayName, "Render whitespace") ARC_REFLECT_ATTR(Category, "View")
            ARC_REFLECT_ATTR(Keywords, "spaces tabs dots arrows invisible characters show")
            ARC_REFLECT_ATTR(Tooltip, "Draw spaces as dots and tabs as arrows: None; Boundary (all but single spaces "
                                      "between words); Selection (inside selections only); All.")
        ARC_REFLECT_FIELD(TextSettings, indentGuides)
            ARC_REFLECT_ATTR(DisplayName, "Indent guides") ARC_REFLECT_ATTR(Category, "View")
            ARC_REFLECT_ATTR(Keywords, "indentation vertical lines nesting levels")
            ARC_REFLECT_ATTR(Tooltip, "Draw a faint vertical line at each indentation level.")
        ARC_REFLECT_FIELD(TextSettings, multilineSearchMaxMB)
            ARC_REFLECT_ATTR(DisplayName, "Multi-line search limit (MB)") ARC_REFLECT_ATTR(Category, "Search")
            ARC_REFLECT_ATTR(Range, 1.0, 4096.0) ARC_REFLECT_ATTR(Flags, CVarFlags::Dev)
            ARC_REFLECT_ATTR(Keywords, "regex newline find replace span lines memory")
            ARC_REFLECT_ATTR(Tooltip, "A find pattern that can match across lines searches a full copy of the file; "
                                      "files larger than this refuse such a search with a message.")
        ARC_REFLECT_FIELD(TextSettings, detectIndentation)
            ARC_REFLECT_ATTR(DisplayName, "Detect indentation") ARC_REFLECT_ATTR(Category, "Indentation")
            ARC_REFLECT_ATTR(Scope, SettingScope::PreferencesProject)
            ARC_REFLECT_ATTR(Keywords, "tabs spaces indent width guess file auto")
            ARC_REFLECT_ATTR(Tooltip, "When a file opens, use the indentation it already has (tabs or spaces, and the "
                                      "width) instead of Tab size / Insert spaces.")
        ARC_REFLECT_FIELD(TextSettings, autoClosePairs)
            ARC_REFLECT_ATTR(DisplayName, "Auto-close pairs") ARC_REFLECT_ATTR(Category, "Indentation")
            ARC_REFLECT_ATTR(Keywords, "brackets quotes parentheses close automatically insert matching")
            ARC_REFLECT_ATTR(Tooltip, "Typing an opening bracket or quote inserts its closing one; typing the closing one "
                                      "over it steps past; Backspace between an empty pair removes both.")
    ARC_END_REFLECT_TYPE()

    ARC_SETTINGS(TextSettings);

    // The shared default sits inside the reflected Range of editor.text.searchCountSliceBytes above.
    static_assert(Text::kDefaultCountSliceBytes >= 4096u && Text::kDefaultCountSliceBytes <= 268435456u,
                  "kDefaultCountSliceBytes must lie in editor.text.searchCountSliceBytes' Range");

    Arcane::Text::SyntaxLimits ToSyntaxLimits(const TextSettings& s)
    {
        Arcane::Text::SyntaxLimits l;
        l.syntaxMaxBytes         = static_cast<std::uint64_t>(s.syntaxMaxMB) << 20;
        l.longLineMaxBytes       = s.longLineMaxBytes;
        l.tokenizeLineBudgetUs   = s.tokenizeLineBudgetUs;
        // Widened and clamped: the cvar's Range (1..50 ms) keeps published
        // values small, but a hand-built TextSettings must not wrap.
        l.highlightFrameBudgetUs = static_cast<std::uint32_t>(
            (std::min<std::uint64_t>)(std::uint64_t(s.highlightFrameBudgetMs) * 1000u, (std::numeric_limits<std::uint32_t>::max)()));
        l.syncCatchUpLines       = s.syncCatchUpLines;
        l.syncCatchUpBudgetUs    = s.syncCatchUpBudgetUs;
        l.bracketScanMaxLines    = s.bracketScanMaxLines;
        l.regex.matchLimit       = s.regexMatchLimit;
        l.regex.depthLimit       = s.regexDepthLimit;
        return l;
    }

    ARC_REFLECT_TYPE(TextFollowSettings)
        ARC_REFLECT_TYPE_ATTR(Settings, "editor.text.follow", SettingScope::PreferencesMachine, ApplyMode::Live, Audience::Editor,
                             "Text Editor")
        ARC_REFLECT_FIELD(TextFollowSettings, maxDebounceMs)
            ARC_REFLECT_ATTR(DisplayName, "Settle a changing file after (ms)") ARC_REFLECT_ATTR(Category, "Files")
            ARC_REFLECT_ATTR(Range, 250.0, 60000.0) ARC_REFLECT_ATTR(Flags, CVarFlags::Dev)
            ARC_REFLECT_ATTR(Keywords, "follow log rotation truncation rewrite debounce settle reload watch")
            ARC_REFLECT_ATTR(Tooltip, "When a program replaces an open file (a rewrite, a truncation, a log rotation), the "
                                      "editor waits for the file to settle before reloading it. A file that keeps changing "
                                      "is reloaded as it is after this many milliseconds, so a log that is truncated and "
                                      "then written without pause still shows.")
    ARC_END_REFLECT_TYPE()

    ARC_SETTINGS(TextFollowSettings);
}
