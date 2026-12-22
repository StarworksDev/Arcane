#include "TextEditor/View/TextModel.hpp"

#include "TextEditor/TextSettings.hpp"

#include <Arcane/Config/Settings.hpp>
#include <Arcane/Text/Core/FoldActions.hpp>

#include <utility>

namespace Arcane::Editor
{
    TextModel::TextModel(Text::Rope text, Text::EolMap eols)
        : owned(std::make_unique<Text::TextBuffer>(std::move(text), std::move(eols))), buffer(*owned)
    {
        editSync.model = this;
        buffer.AddObserver(editSync);
        SyncDisplay();
    }

    TextModel::TextModel(Text::TextBuffer& shared) : owned(), buffer(shared)
    {
        editSync.model = this;
        buffer.AddObserver(editSync);
        SyncDisplay();
    }

    TextModel::~TextModel() { buffer.RemoveObserver(editSync); }

    void TextModel::EditSync::OnBufferEdited(std::span<const Text::EditShift> edits, std::uint64_t)
    {
        model->folds.OnEdits(edits);
        if (model->followForeignEdits && !model->editing)
            model->selections.ApplyEdits(edits);
    }

    void TextModel::SyncDisplay()
    {
        // Rebuild when the buffer version OR the folded set changed, so folding through
        // FoldModel directly (vim, view-state restore) needs only model.SyncDisplay().
        const Text::Rope& rope = buffer.Text();
        std::vector<Text::FoldRange> folded = folds.Folded(rope);
        if (displaySynced && displaySyncedVersion == buffer.Version() && folded == displaySyncedFolds)
            return;
        Text::SyncDisplay(folds, display, rope);
        displaySyncedVersion = buffer.Version();
        displaySyncedFolds = std::move(folded);
        displaySynced = true;
    }

    Text::EditContext DefaultEditContext(TextModel& model)
    {
        model.SyncDisplay();
        Text::EditContext ctx;
        ApplyEditSettings(Arcane::Settings<TextSettings>(), ctx);
        ctx.display = &model.display;
        return ctx;
    }
}
