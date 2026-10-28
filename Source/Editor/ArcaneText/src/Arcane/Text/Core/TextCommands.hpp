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

#include <Arcane/Text/Core/TextBuffer.hpp>
#include <Arcane/Modules/ArcaneTextApi.hpp>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace Arcane::Text
{
    // What the commands read. The editor fills it from TextSettings
    // (Editor::ApplyEditSettings) and, from TE3, from the grammar.
    struct EditContext
    {
        std::uint32_t tabSize = 4;    // editor.text.tabSize (TextSettingsTest pins the defaults equal)
        bool insertSpaces = true;     // editor.text.insertSpaces
        bool autoIndent = true;       // editor.text.autoIndent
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
        void EditEach(TransactionKind kind, const PerSelectionEdit& f);
        // Op text must be LF-only; the caller normalizes (TextBuffer asserts in Debug).
        void EditAndMap(TransactionKind kind, std::vector<EditOp> ops, Bias cursorBias, Bias startBias, Bias endBias);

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
        [[nodiscard]] std::vector<std::string> CopySelections() const;
        bool Undo();
        bool Redo();

        [[nodiscard]] static std::string NormalizeNewlines(std::string_view text);

    private:
        TextBuffer&   m_buffer;
        SelectionSet& m_sels;
        EditContext   m_ctx;
    };
}
