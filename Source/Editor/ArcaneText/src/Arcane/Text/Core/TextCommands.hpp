#pragma once

// The single mutation and motion layer (spec s2.1). TextCommands is the only
// place text changes or selections move: the normal keymap (s7), the vim layer
// (s6), the find bar and spec 2's palette all call it. Every command
//   1. runs inside one TextBuffer transaction,
//   2. transforms every selection with a per-selection function
//      (EditEach / SelectionSet::MoveWith, MoveHeadsWith, MoveCursorsWith),
//   3. submits one batched Edit,
// which is what makes every command multi-cursor-correct and atomic, and what
// lets vim operators reuse these commands (s6.2).

#include <Arcane/Text/Core/DisplayMap.hpp>
#include <Arcane/Text/Core/TextBuffer.hpp>
#include <Arcane/Modules/ArcaneTextApi.hpp>

#include <bitset>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace Arcane::Text
{
    // Display-column metric for vertical motion and column cursors. Display
    // columns belong to the view (spec s3.2); the core default counts one column
    // per grapheme and expands tabs, and TE2's view supplies glyph-aware widths.
    class ARC_TEXT_API ColumnModel   // exported: TE2's view derives from it, and GraphemeColumnModel's base must be (C4275)
    {
    public:
        virtual ~ColumnModel() = default;
        [[nodiscard]] virtual std::uint32_t ColumnOf(const Rope& text, ByteOffset offset) const = 0;
        // The last boundary on `row` whose column is <= column (the row end when the row is shorter).
        [[nodiscard]] virtual ByteOffset OffsetAtColumn(const Rope& text, std::uint32_t row, std::uint32_t column) const = 0;
    };

    class ARC_TEXT_API GraphemeColumnModel final : public ColumnModel
    {
    public:
        explicit GraphemeColumnModel(std::uint32_t tabSize = 4) : m_tab(tabSize == 0 ? 1 : tabSize) {}
        [[nodiscard]] std::uint32_t ColumnOf(const Rope& text, ByteOffset offset) const override;
        [[nodiscard]] ByteOffset OffsetAtColumn(const Rope& text, std::uint32_t row, std::uint32_t column) const override;

    private:
        std::uint32_t m_tab;
    };

    // Word characters (vim's iskeyword; a grammar's "wordChars", TE3). ASCII
    // from the set; every non-ASCII code point outside a whitespace/punctuation/
    // symbol table counts as a letter or digit (approximating \p{L}\p{N}, s11.3).
    struct ARC_TEXT_API WordChars
    {
        std::bitset<128> ascii;
        WordChars();   // [A-Za-z0-9_]
        [[nodiscard]] static WordChars FromSpec(std::string_view spec);   // "A-Za-z0-9_": ranges and single characters
        [[nodiscard]] bool IsWord(char32_t cp) const noexcept;

    private:
        explicit WordChars(std::bitset<128> bits) : ascii(bits) {}   // FromSpec's starting point
    };

    enum class CharClass : std::uint8_t { Whitespace, Newline, Word, Punctuation };
    [[nodiscard]] ARC_TEXT_API CharClass ClassifyChar(char32_t cp, bool valid, const WordChars& words) noexcept;   // an invalid byte is Punctuation

    // A grammar's comment tokens (.arcsyntax "comment", TE3). Empty = the language has none.
    struct CommentTokens
    {
        std::string line;         // "//", "#", "--"
        std::string blockBegin;   // "/*"
        std::string blockEnd;     // "*/"
    };

    // What the commands read. The editor fills it from TextSettings
    // (Editor::ApplyEditSettings) and, from TE3, from the grammar.
    struct EditContext
    {
        std::uint32_t tabSize = 4;    // editor.text.tabSize (TextSettingsTest pins the defaults equal)
        bool insertSpaces = true;     // editor.text.insertSpaces
        bool autoIndent = true;       // editor.text.autoIndent
        WordChars wordChars;                    // grammar-derived from TE3
        const DisplayMap* display = nullptr;    // the view's fold layer; null = every row visible
        const ColumnModel* columns = nullptr;   // the view's column metric; null = GraphemeColumnModel(tabSize)
        std::uint32_t maxCursors = 10000;                     // editor.text.maxCursors
        std::function<bool(std::size_t requested)> confirmCursors;   // asked above maxCursors; null = refuse (spec s3.2)
        CommentTokens comment;   // grammar-derived (TE3)
    };

    class ARC_TEXT_API TextCommands
    {
    public:
        // One selection's edit: op replaces part of the text; anchor/head are the
        // selection's new ends RELATIVE to op.range.begin in the text after the op.
        struct SelectionEdit
        {
            EditOp     op;
            ByteOffset anchor = 0;
            ByteOffset head = 0;
        };
        using PerSelectionEdit = std::function<std::optional<SelectionEdit>(const Selection&)>;

        TextCommands(TextBuffer& buffer, SelectionSet& selections, EditContext context = {});
        TextCommands(const TextCommands&) = delete;
        TextCommands& operator=(const TextCommands&) = delete;

        [[nodiscard]] TextBuffer& Buffer() noexcept { return m_buffer; }
        [[nodiscard]] SelectionSet& Selections() noexcept { return m_sels; }
        [[nodiscard]] const EditContext& Context() const noexcept { return m_ctx; }
        void SetContext(EditContext context);

        // ---- the engine (spec s2.1; vim operators reuse it, s6.2) ----
        // true when the Edit applied; false on refusal or when there was nothing to edit.
        bool EditEach(TransactionKind kind, const PerSelectionEdit& f);
        // Op text must be LF-only; the caller normalizes (TextBuffer asserts in Debug).
        bool EditAndMap(TransactionKind kind, std::vector<EditOp> ops, Bias cursorBias, Bias startBias, Bias endBias);

        // ---- caller-computed selections (CANON A3) ----
        // No text change. id 0 -> AllocateId(); next[primaryIndex] (clamped to the
        // last) becomes Primary(); Replace() normalizes and merges; offsets are
        // clamped to the text. An empty `next` is ignored.
        void SetSelections(std::vector<Selection> next, std::size_t primaryIndex);
        void SetSelections(std::vector<Selection> next);   // the last element is primary
        // One transaction: Edit(ops) when non-empty, then selections := after
        // (POST-edit offsets, SetSelections' id rule). Empty ops: only the
        // selections change (no undo entry). Empty after: the current selections
        // map through the edit (Left, Left, Right).
        // Op text must be LF-only; the caller normalizes (TextBuffer asserts in Debug).
        void ApplyEdits(TransactionKind kind, std::vector<EditOp> ops, std::vector<Selection> after, std::size_t primaryIndex);

        // ---- editing ----
        void InsertText(std::string_view text);                        // typed text: kind Typing
        void Paste(std::string_view text);                             // one text at every selection: kind Other
        void InsertPerSelection(std::span<const std::string> texts);   // one text per selection when counts match
        void DeleteSelections();
        void Backspace();
        void DeleteForward();

        // ---- indentation (spec s6.4: tab width and spaces/tabs are editor-wide) ----
        void Newline();    // kind Typing; autoIndent copies the row's indentation up to the cursor
        void Tab();        // multi-row selections: Indent(); else spaces to the next tab stop (or a tab)
        void Indent();     // one indent unit at the start of every covered non-blank row
        void Outdent();    // removes one tab, or up to tabSize leading spaces, per covered row

        // ---- motions (each breaks the undo group first, spec s3.3) ----
        void MoveLeft(bool extend);
        void MoveRight(bool extend);
        void MoveWordLeft(bool extend);
        void MoveWordRight(bool extend);
        void MoveUp(bool extend);
        void MoveDown(bool extend);
        void MovePageUp(std::uint32_t rows, bool extend);
        void MovePageDown(std::uint32_t rows, bool extend);
        void MoveLineStart(bool extend);   // smart home: first non-blank, then column 0
        void MoveLineEnd(bool extend);
        void MoveDocumentStart(bool extend);
        void MoveDocumentEnd(bool extend);
        void SelectAll();
        void DeleteWordBack();
        void DeleteWordForward();

        // ---- multi-cursor (spec s7; vim gb reuses AddNextMatch, s6.2) ----
        bool AddNextMatch();             // Ctrl+D
        bool SelectAllMatches();         // Alt+F3
        bool SplitSelectionIntoLines();  // Ctrl+Shift+L
        bool AddCursorAbove();           // Ctrl+Alt+Up
        bool AddCursorBelow();           // Ctrl+Alt+Down
        void SingleSelection();          // keep the primary only

        // ---- line operations (spec s7) ----
        void SelectLine();       // Ctrl+L
        bool DuplicateLines();   // Ctrl+Shift+D
        bool DeleteLines();      // Ctrl+Shift+K
        bool MoveLinesUp();      // Alt+Up
        bool MoveLinesDown();    // Alt+Down
        bool JoinLines();        // Ctrl+J

        // ---- comments (spec s7; vim gc reuses ToggleLineComment, s6.3) ----
        bool ToggleLineComment();    // Ctrl+/
        bool ToggleBlockComment();   // Ctrl+Shift+/

        [[nodiscard]] std::optional<ByteRange> WordRangeAt(ByteOffset offset) const;   // the word containing or ending at offset
        [[nodiscard]] bool ConfirmCursorCount(std::size_t requested) const;            // the s3.2 maxCursors gate
        // Plain, case-sensitive search; TE4's TextSearch adds regex, case and whole word.
        [[nodiscard]] static std::optional<ByteOffset> FindForward(const Rope& text, std::string_view needle, ByteOffset from);
        [[nodiscard]] static std::vector<ByteOffset> FindAll(const Rope& text, std::string_view needle);   // non-overlapping

        // ---- pure motion helpers (vim motions reuse them, spec s6.2) ----
        [[nodiscard]] ByteOffset WordLeftFrom(ByteOffset offset) const;
        [[nodiscard]] ByteOffset WordRightFrom(ByteOffset offset) const;
        // `rows` display rows from head's row at the goal column (head's own column when unset).
        // The caller must keep m_ctx.display in sync with the rope's line count (the target row is clamped to the rope regardless).
        // Beyond the edges: the document start/end, or the first/last row when clampToRows.
        [[nodiscard]] std::pair<ByteOffset, std::uint32_t> VerticalTarget(ByteOffset head, std::int64_t rows,
                                                                          std::optional<std::uint32_t> goal, bool clampToRows) const;
        [[nodiscard]] const ColumnModel& Columns() const noexcept { return m_ctx.columns ? *m_ctx.columns : m_defaultColumns; }
        [[nodiscard]] std::vector<std::string> CopySelections() const;
        bool Undo();
        bool Redo();
        // ---- save-time transforms (text editor spec s5.3; TE2-16) ----
        // Each is ONE undo step: EditAndMap(TransactionKind::Other, ops, Left,
        // Left, Right). False, and no transaction, when nothing would change.
        bool TrimTrailingWhitespace();   // spaces and tabs at every line end
        bool EnsureFinalNewline();       // a non-empty text ends with a line break

        [[nodiscard]] static std::string NormalizeNewlines(std::string_view text);

    private:
        bool AddCursorVertical(int direction);
        bool MoveLines(int direction);
        [[nodiscard]] bool IsGraphemeBoundary(ByteOffset at) const;
        [[nodiscard]] bool IsWholeWord(ByteRange r) const;
        [[nodiscard]] bool MatchAccepted(ByteRange r, bool wholeWord) const;   // grapheme-aligned, and word-bounded when asked
        [[nodiscard]] bool WordModeActive(const std::string& needle) const;
        void RememberWordMode(const std::string& needle);

        // target(const Selection&) -> std::pair<ByteOffset, std::optional<std::uint32_t>> (new head, goal).
        template <class F>
        void Move(bool extend, F&& target)
        {
            m_buffer.BreakUndoGroup();
            if (extend)
            {
                m_sels.MoveWith([&](Selection& s) {
                    auto [head, goal] = target(s);
                    s.head = head;
                    s.goalColumn = goal;
                });
                return;
            }
            m_sels.MoveWith([&](Selection& s) {
                auto [head, goal] = target(s);
                s.anchor = s.head = head;
                s.goalColumn = goal;
            });
        }

        TextBuffer&   m_buffer;
        SelectionSet& m_sels;
        EditContext   m_ctx;
        GraphemeColumnModel m_defaultColumns;

        struct WordMode
        {
            std::string needle;
            std::vector<Selection> sels;   // the set AddNextMatch last produced
        };
        std::optional<WordMode> m_wordMode;
    };
}
