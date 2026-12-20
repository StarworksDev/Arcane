#include "TextEditor/Document/OpenAsText.hpp"

#include "Documents/DocumentHost.hpp"
#include "TextEditor/Document/TextFileIO.hpp"
#include "TextEditor/View/TextSyntaxService.hpp"

#include <Arcane/Project/AssetRegistry.hpp>

#include <memory>
#include <utility>

namespace Arcane::Editor
{
    TextDocument* OpenAsTextFlow::Open(const std::filesystem::path& path)
    {
        lastError.clear();
        // Spec s5.3: any spelling of an open file is its one tab. The host
        // keys text documents by CanonicalFilePath (TE2-5), so the RAW path is
        // canonicalised FIRST and the lookup asks with that spelling (a
        // differently-cased or `..` path finds the existing tab).
        const std::filesystem::path canonical = CanonicalFilePath(path).value_or(path);
        if (EditorDocument* existing = docs.FindByCanonicalPath(canonical))
            if (auto* text = dynamic_cast<TextDocument*>(existing))
            {
                docs.FocusDocument(*text);   // NoteReopened + the tab comes forward, as DocumentHost::OpenPath does
                return text;
            }

        std::string error;
        std::unique_ptr<TextDocument> doc = TextDocument::Open(path, services, error);
        if (!doc)
        {
            lastError = std::move(error);
            return nullptr;
        }
        // TE2-19's HasDedicatedFactory, never HasFactory: after TE2-20 HasFactory
        // is true for every text route and the fallback, so every file would lock.
        if (docs.HasDedicatedFactory(canonical))
            doc->SetReadOnlyLock(true);   // spec s5.4: read-only until Enable editing
        auto* opened = static_cast<TextDocument*>(docs.Add(std::move(doc)));
        docs.FocusDocument(*opened);      // a fresh tab is focused, as OpenPath's are
        return opened;
    }

    void OpenAsTextFlow::AfterSave(const TextDocument& saved) const
    {
        const std::filesystem::path file = saved.CanonicalPath();
        Arcane::Guid guid = saved.AssetGuid();
        if (!guid.IsValid())
            guid = Arcane::AssetRegistry::PeekId(file).value_or(Arcane::Guid::Nil());
        if (!guid.IsValid())
            return;   // not an asset: TE2's save is the whole story
        // The saved text document is the origin; ApplyExternalAssetChange
        // skips text documents anyway (TE2-17 polls its own file).
        (void)ApplyExternalAssetChange(docs, guid, reload, &saved);
        if (afterAssetSave)
            afterAssetSave(file);
    }

    void ComposeTextAfterSave(TextAfterSaveLinks links, DocumentHost& docs, TextDocumentServices& services)
    {
        // `docs` is captured by reference: the host outlives every text document
        // (the app's m_documents; a test's fixture host).
        services.afterSave = [&docs, links = std::move(links)](TextDocument& saved)
        {
            // 1. TE3-30 (spec s4.1): a saved grammar reloads live.
            if (links.syntax)
                links.syntax->NotifySaved(saved.CanonicalPath());
            // 2. TE6-12 (spec s5.4): the asset path. The history pointer is read
            //    per save, not captured once at startup. The flow carries empty
            //    services: AfterSave never opens a document.
            const OpenAsTextFlow flow{ docs,
                                       links.reloadContext ? links.reloadContext() : ExternalReloadContext{},
                                       links.afterAssetSave, TextDocumentServices{}, {} };
            flow.AfterSave(saved);
        };
    }
}
