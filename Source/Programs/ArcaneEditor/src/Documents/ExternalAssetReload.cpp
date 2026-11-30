#include "Documents/ExternalAssetReload.hpp"

#include "Documents/DocumentHost.hpp"
#include "TextEditor/Document/TextDocument.hpp"

#include <Arcane/Edit/CommandStack.hpp>

namespace Arcane::Editor
{
    ExternalReloadResult ReloadAndClearHistory(EditorDocument& doc, const ExternalReloadContext& ctx)
    {
        const ExternalReloadResult r = doc.ReloadFromExternalChange();
        if (r != ExternalReloadResult::Reloaded)
            return r;
        doc.ExpireHistory();                       // every pre-reload step now holds a dead anchor
        if (ctx.undo)
            (void)ctx.undo->PruneExpired();        // ...and is removed, not merely skipped
        if (ctx.invalidateInspector)
            ctx.invalidateInspector(doc);          // its Inspector history keys named the old objects
        doc.ExternalStrip().NoteHistoryCleared();
        return r;
    }

    ExternalChangeOutcome ApplyExternalAssetChange(DocumentHost& docs, const Arcane::Guid& guid,
                                                   const ExternalReloadContext& ctx, const EditorDocument* origin)
    {
        // The strongest outcome wins, ranked by the enum's declaration order:
        // NoDocument < Unchanged < Reloaded < Conflict < Failed < Unsupported.
        // NoDocument is the lowest rank, so any matched document replaces it.
        ExternalChangeOutcome best = ExternalChangeOutcome::NoDocument;
        const auto rank = [](ExternalChangeOutcome o) { return static_cast<int>(o); };
        docs.ForEach([&](EditorDocument& d)
        {
            if (&d == origin || d.AssetGuid() != guid || dynamic_cast<TextDocument*>(&d))
                return;
            ExternalChangeOutcome o = ExternalChangeOutcome::Unsupported;
            if (!d.DiskDiffersFromSaved())
            {
                // The file still holds this document's last load/save: our own
                // save's echo (or a touch). Dirty or not, nothing to reload and
                // nothing to ask -- edits made after that save are kept (6.2).
                o = ExternalChangeOutcome::Unchanged;
            }
            else if (d.Dirty())
            {
                // s5.4: "has unsaved changes -> shows its own conflict banner
                // instead of silently losing either side".
                EditorDocument* target = &d;
                d.ExternalStrip().NoteConflict(d.Title(), [target, ctx] { (void)ReloadAndClearHistory(*target, ctx); });
                o = ExternalChangeOutcome::Conflict;
            }
            else
            {
                switch (ReloadAndClearHistory(d, ctx))
                {
                    case ExternalReloadResult::Unchanged:   o = ExternalChangeOutcome::Unchanged; break;
                    case ExternalReloadResult::Reloaded:    o = ExternalChangeOutcome::Reloaded; break;
                    case ExternalReloadResult::Failed:      o = ExternalChangeOutcome::Failed; break;
                    case ExternalReloadResult::Unsupported: o = ExternalChangeOutcome::Unsupported; break;
                }
            }
            if (rank(o) > rank(best))
                best = o;
        });
        return best;
    }
}
