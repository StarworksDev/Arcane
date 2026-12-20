#pragma once
// Text editor spec s5.4 (D10): Open as Text, the app-free half of
// EditorApp::OpenAsText. The Assets "Open as text" entry points reach it
// through EditorApp::OpenAsText (TE7-11 re-routes them through FileOpener,
// whose Arcane backend, TE7-9, calls the same function); the [text-astext]
// witness drives it directly. A file whose extension has a DEDICATED editor
// opens locked.
#include "Documents/ExternalAssetReload.hpp"
#include "TextEditor/Document/TextDocument.hpp"

#include <filesystem>
#include <functional>
#include <string>

namespace Arcane::Editor
{
    class DocumentHost;
    class TextSyntaxService;

    struct OpenAsTextFlow
    {
        DocumentHost&         docs;
        ExternalReloadContext reload;
        // App extras after an ASSET was saved as text (cache invalidation by
        // kind, the asset-watch re-baseline); may be empty.
        std::function<void(const std::filesystem::path&)> afterAssetSave;
        // The services every text document the app opens carries (syntax,
        // clipboard, the composed afterSave). Additive to CANON A10.
        TextDocumentServices  services;
        // Why the last Open returned null (TE2-15's error text); empty after a success.
        std::string           lastError;

        // Focus the existing text tab for `path` (TE2's canonical identity), or
        // open one; either way the tab is brought forward (DocumentHost::FocusDocument).
        TextDocument* Open(const std::filesystem::path& path);
        // The afterSave link (CANON B21): for an asset, every other open
        // editor of it reloads (clean) or shows its conflict banner (dirty),
        // then afterAssetSave runs. A non-asset save does nothing here.
        void AfterSave(const TextDocument& saved) const;
    };

    // What the after-save steps need from their owner (the app, or a test).
    struct TextAfterSaveLinks
    {
        TextSyntaxService* syntax = nullptr;                                 // TE3-30's step; null = no grammar reload
        std::function<ExternalReloadContext()> reloadContext;                // asked per save (the app's history is null in Play)
        std::function<void(const std::filesystem::path&)> afterAssetSave;    // the app's cache invalidation + mtime re-baseline
    };

    // D-R7: THE one assignment of TextDocumentServices::afterSave for text
    // documents. Every successful Save / Save As then runs, in order:
    //   1. TE3-30: a saved grammar reloads live (syntax->NotifySaved);
    //   2. TE6-12: a saved asset reloads its clean dedicated editor, or raises
    //      its conflict banner, then afterAssetSave (OpenAsTextFlow::AfterSave).
    // EditorApp calls it in TE2-20's route block; the F4 test calls it on a
    // test DocumentHost. No other code assigns afterSave.
    void ComposeTextAfterSave(TextAfterSaveLinks links, DocumentHost& docs, TextDocumentServices& services);
}
