#pragma once
// Text editor spec s5.4: "the same rule applies to any external change that
// reloads an asset under a clean dedicated editor". ONE function every
// trigger calls -- PollAssetWatch's mtime sweep and Open as Text's save.
#include "Documents/EditorDocument.hpp"

#include <Arcane/Guid.hpp>

#include <cstdint>
#include <functional>

namespace Arcane { class CommandStack; }

namespace Arcane::Editor
{
    class DocumentHost;

    struct ExternalReloadContext
    {
        Arcane::CommandStack* undo = nullptr;                      // the ONE editor history (EditorApp::m_undo); null = no history to prune
        std::function<void(EditorDocument&)> invalidateInspector;  // InspectorHost::InvalidateSource (prune-on-invalidate)
    };

    enum class ExternalChangeOutcome : std::uint8_t { NoDocument, Unchanged, Reloaded, Conflict, Failed, Unsupported };

    // Reload `doc` from disk discarding its working copy, then clear its
    // history: re-mint its anchor, prune the stack, invalidate its Inspector
    // history, show the toolbar note. Unchanged/Failed/Unsupported clear nothing.
    ExternalReloadResult ReloadAndClearHistory(EditorDocument& doc, const ExternalReloadContext& ctx);

    // Every open document for `guid` (except `origin` and text documents,
    // which TE2's own watcher handles): the file still its last save ->
    // Unchanged (dirty or clean, finding 6.2); clean -> ReloadAndClearHistory;
    // dirty -> the conflict banner. Returns the strongest outcome seen.
    ExternalChangeOutcome ApplyExternalAssetChange(DocumentHost& docs, const Arcane::Guid& guid,
                                                   const ExternalReloadContext& ctx,
                                                   const EditorDocument* origin = nullptr);
}
