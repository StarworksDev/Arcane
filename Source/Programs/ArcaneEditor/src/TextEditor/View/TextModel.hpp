#pragma once

// The text a view shows and edits (text editor spec s2, s3): a buffer, this
// view's selections and the buffer-row <-> display-row map. TextDocument's
// primary model owns its buffer; a split view (TE4-17) builds a second model
// over the SAME buffer with the shared-buffer constructor, with its own
// SelectionSet + DisplayMap (CANON A7).

#include <Arcane/Text/Core/DisplayMap.hpp>
#include <Arcane/Text/Core/EolMap.hpp>
#include <Arcane/Text/Core/Rope.hpp>
#include <Arcane/Text/Core/Selection.hpp>
#include <Arcane/Text/Core/TextBuffer.hpp>
#include <Arcane/Text/Core/TextCommands.hpp>

#include <cstdint>
#include <memory>

namespace Arcane::Editor
{
    struct TextModel
    {
        // A model that owns a new buffer over `text` (history empty, clean).
        explicit TextModel(Text::Rope text, Text::EolMap eols = {});
        // A model over a buffer someone else owns (a split view's second model).
        explicit TextModel(Text::TextBuffer& shared);
        TextModel(const TextModel&) = delete;
        TextModel& operator=(const TextModel&) = delete;

        std::unique_ptr<Text::TextBuffer> owned;   // declared BEFORE `buffer`; null when shared
        Text::TextBuffer&  buffer;
        Text::SelectionSet selections;
        Text::DisplayMap   display;

        // Rebuilds `display` when the buffer's version (TE4-12: or the fold
        // set) changed since the last call. Called at the start of
        // TextEditorView::Draw and by DefaultEditContext before every command.
        void SyncDisplay();

        // SyncDisplay's bookkeeping.
        std::uint64_t displaySyncedVersion = 0;
        bool          displaySynced = false;
    };

    // The EditContext every command over `model` takes: model.SyncDisplay(),
    // then today's editor.text.* editing settings (ApplyEditSettings) and the
    // model's display map. TE4-24's TextDocument::MakeEditContext builds on it.
    [[nodiscard]] Text::EditContext DefaultEditContext(TextModel& model);
}
