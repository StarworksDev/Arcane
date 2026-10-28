#include "TextEditor/View/TextModel.hpp"

#include "TextEditor/TextSettings.hpp"

#include <Arcane/Config/Settings.hpp>

#include <utility>

namespace Arcane::Editor
{
    TextModel::TextModel(Text::Rope text, Text::EolMap eols)
        : owned(std::make_unique<Text::TextBuffer>(std::move(text), std::move(eols))), buffer(*owned)
    {
        SyncDisplay();
    }

    TextModel::TextModel(Text::TextBuffer& shared) : owned(), buffer(shared)
    {
        SyncDisplay();
    }

    void TextModel::SyncDisplay()
    {
        if (displaySynced && displaySyncedVersion == buffer.Version())
            return;
        display.SetFolds({}, buffer.Text().LineCount());   // no folds before TE4-12
        displaySyncedVersion = buffer.Version();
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
