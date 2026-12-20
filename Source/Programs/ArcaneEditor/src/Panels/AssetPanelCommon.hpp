#pragma once

// Shared contracts and chrome for the three asset panels (panel-split spec
// s5). One actions type, one services type, one create menu -- every panel
// returns/consumes the same shapes so the host consumes them identically.

#include "Project/AssetFileOps.hpp"   // AssetOpRequest (AssetPanelActions::fileOp, AssetPanelServices::fileOpRefusal)

#include <Arcane/Guid.hpp>

#include <imgui.h>   // ImVec4 (RefusedStyle)

#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <vector>
#include <Arcane/Core/Constant.hpp>

namespace Arcane { class Project; }

namespace Arcane::Editor
{
    class AssetActivityLog;
    class AssetPanelModel;
    // AssetBrowserPanel.hpp -- forward-declared rather than included: that
    // header already includes THIS one (AssetPanelActions/Services + the
    // create menu), so pulling it in here would be circular.
    // RevealAssetInBrowser below only needs a reference to the type;
    // AssetPanelCommon.cpp, which has the real definition to call into,
    // includes AssetBrowserPanel.hpp itself.
    struct AssetBrowserPanelState;
    // AssetPanelModel.hpp -- forward-declared for the same reason: only a
    // pointer type is needed below (ScenesByName's return), and pulling the
    // full header in here is not required for that.
    struct AssetPanelEntry;
    struct PopupAnchor;   // Widgets/EditorWidgets.hpp -- by reference only
    // AssetPanelModel.hpp's CookState enum (fixed std::uint8_t underlying
    // type, forward-declarable the same way a scoped enum with an explicit
    // base always is) -- CookStateLabel below only needs the TYPE for its
    // parameter, not the enumerators, so pulling in the model header for it
    // is not required.
    enum class CookState : std::uint8_t;
    // Panels/CreateAssetDialog.hpp's create kind, by value only (CreatePrefillFor).
    enum class CreateAssetKind : std::uint8_t;
    // Documents/DocumentHost.hpp -- forward-declared for OpenAssetRow below,
    // which only needs a reference to the type; the definition it calls into
    // (AssetPanelCommon.cpp) already includes the real header.
    class DocumentHost;

    // Row/menu actions the APP resolves after the draw -- same "panel
    // reports, app performs" split the old (retired) AssetBrowserActions used
    // (dialogs and file IO never happen inside the panel draw). A superset of
    // that retired struct: adds `copyGuid` (spec s6's new context-menu entry)
    // and the unified-create pair (`requestCreateKind`/`createPrefillParent`,
    // Task 12). Task 9's placeholder body never raised the row-action fields
    // (no rows existed yet -- Task 10 draws them), but the struct carried the
    // full shape from the start so later tasks could extend this exact
    // contract rather than a new one.
    struct AssetPanelActions   // superset of the old (retired) AssetBrowserActions
    {
        Arcane::Guid createInstanceOf, createSpriteFrom, setBootScene,
                     showInExplorer, copyPath, copyGuid,
                     // Open as text: the asset file in Arcane's text editor
                     // (EditorApp::OpenAsText; an asset with its own editor
                     // opens locked behind Enable editing, text editor spec s5.4).
                     openAsText,
                     // Open in system editor: hand the asset file to the OS
                     // default handler (OsShell::OpenAsText, falling back to
                     // Open With; input editor spec s6). TE7-11 routes both
                     // through FileOpener.
                     openInSystemEditor;
        std::filesystem::path openScene;
        // Source/ in the Asset Browser, step 2: a Source row's Open (double-
        // click, the Asset page's Open button, the context menu's Open --
        // all three land in OpenAssetRow) asks the host to open THIS file in
        // Visual Studio (EditorApp::OpenInIde -> IdeLaunch). A path, like
        // openScene, because the host needs the resolved file and the panel
        // already has it; empty = no request this frame. Source files have no
        // DocumentHost factory on purpose -- the IDE is their editor.
        std::filesystem::path openInIde;
        // Unified create (Task 12): request the create dialog for a kind.
        // -1 = none. Values are **CreateAssetKind** (Panels/CreateAssetDialog.hpp)
        // -- NOT AssetKind, which numbers differently. A producer starting
        // from an AssetKind (the rail's per-kind "+") converts through
        // CreateKindForAssetKind before writing here; this field never
        // carries a raw AssetKind.
        int  requestCreateKind = -1;
        Arcane::Guid createPrefillParent;   // instance parent / sprite texture prefill
        // F4 plan 1 Task 11 (spec s8): `Create > Mesh > <primitive>` raises
        // requestCreateKind = Mesh AND this MeshSource value; the app copies
        // it into CreateAssetRequest::prefillMeshSource. -1 = no preset.
        int  requestMeshSource = -1;

        // Plan 2 Task 7 (Status lens): the two needs-attention card buttons,
        // reported under exactly the same split as every field above -- the
        // panel never invalidates an artifact and never touches panel
        // visibility itself.
        //
        // `recook` names the refused asset the user asked to re-cook. The
        // host's consumer is pinned by the plan's Ruling 8:
        // InvalidateArtifact + ERASE that guid's cook-diagnostic row +
        // PublishCookDiagnostics + CookQueue::NoteChanged + MarkDirty --
        // erasing the row is what flips the card Refused -> Queued honestly
        // (with no row, IsCookPending re-derives the state from the artifact
        // store on the source's current cook key), and a source that still
        // cannot cook re-fails and puts the row back.
        //
        // `showProblems` asks the host to surface the Problems pane and
        // NOTHING more (Ruling 9 / spec s9.2 verbatim: "jumps to the pane").
        // Deliberately not a guid: no pre-filtering is specified, so none is
        // invented.
        Arcane::Guid recook;
        bool         showProblems = false;

        // Panel-split spec s7.1 (Task 3): three former DIRECT `state.lens`
        // writers -- the digest chip, the Unreferenced card's Reveal
        // button, and the Scenes card's "Focus in Graph" -- promoted to
        // actions for the same reason `showProblems` already is one: once
        // the split lands (Task 7) these cross INTO another panel's window,
        // and "the panel mutates a sibling panel's state directly" is
        // exactly the layering wart `showProblems`'s own header comment
        // never allowed for the Problems pane. Each raise site gates itself
        // on the matching AssetPanelServices bool below BEFORE writing here
        // (R1/s7.3: focus if open, else disabled) -- a consumer does not
        // need to re-derive that gate, only perform the effect.
        bool         showStatus = false;   // digest chip (Browse/Graph -> Status)
        Arcane::Guid revealInBrowse;       // Unreferenced card -> Browse
        Arcane::Guid focusInGraph;         // Scenes card -> Graph
        // An asset-reference cell's name double-click (spec 2026-09-30 s4.2):
        // QUEUED so the open never mutates DocumentHost's list mid-draw; the
        // host routes it through OpenAssetRow next frame.
        Arcane::Guid openAsset;
        // T5 s7.10: Browser focused, no popup over it, no text field, and no
        // inline rename box open (T5 s7.6: the box owns the keys). Written
        // once per frame by DrawAssetBrowserPanel on
        // the TOP window (so a focused toolbar or tab counts, not only the
        // table); its key block and the app's entity-clipboard fold
        // (FoldEntityClipboardShortcuts) both read this one value.
        bool ownsEditKeys = false;
        // T5 s7.6: a file operation the user committed this frame (the
        // inline rename box's Enter, later Duplicate/Delete/Move); the host
        // runs it through EditorApp::RunAssetOp, which re-plans from fresh
        // facts. `requestRename` asks the host for the Rename modal (the
        // asset page's pencil: a page has no row to put a box on).
        // `requestDelete` (s7.5: Del, the row menu, the page's trash) asks the
        // host for the ONE delete-confirm modal; nothing deletes unconfirmed.
        std::optional<AssetOpRequest> fileOp;
        Arcane::Guid requestRename;
        std::vector<Arcane::Guid> requestDelete;
        // T5 s7.8: `requestMoveTo` (the row menu's Move to...) asks the host
        // for the Move to... modal over these guids; `requestNewFolder` asks
        // for the New Folder modal under that parent (relative to Content/,
        // "" = Content/ itself: the Browser's background menu).
        std::vector<Arcane::Guid> requestMoveTo;
        std::optional<std::string> requestNewFolder;
    };

    // The Assets panel's read-only host seams. Originally just the
    // thumbnail resolver (Plan 1 Task 7's AssetServices,
    // consumed here per its own header comment: "Task 9's AssetPanelServices
    // consumes this exact callable"). Guid -> an ImGui texture id via the
    // chrome context's texture cache; 0 = unavailable, caller falls back to
    // the kind icon. Task 9's placeholder body never calls this; Task 10's
    // rows are the first consumer. Plan 2 Task 7 added the two Status-lens
    // seams beside it (see each field); every one of them is a READ the host
    // answers -- effects still travel the other way, through
    // AssetPanelActions.
    struct AssetPanelServices
    {
        std::function<std::uint64_t(const Arcane::Guid&)> resolveAssetThumb;

        // Plan 2 Task 7 (Status lens): the refusal DETAIL line for one guid,
        // resolved by the HOST out of its own cook-diagnostic accumulator
        // (EditorApp::m_cookDiagnostics -- detail, or message when the
        // diagnostic carries no detail). `nullopt` when there is no PERMANENT
        // row for the guid, in which case the card falls back to the bare
        // "cook refused" line. A seam rather than a direct read for the same
        // reason resolveAssetThumb is one: this panel compiles with zero
        // knowledge of Arcane::Diagnostic or the host's bookkeeping.
        std::function<std::optional<std::string>(const Arcane::Guid&)> cookDetailFor;

        // Plan 2 Task 5's session activity ring, borrowed non-owning (the
        // host owns it for the whole session; it is Clear()ed, never
        // destroyed, on a project switch). Wired here in Task 7 so the
        // services contract lands in one edit; Task 8's activity feed is its
        // first reader. May be null -- a caller must guard.
        const AssetActivityLog* activity = nullptr;

        // Panel-split spec s7.3 (Task 3): host-filled every frame from
        // m_panelVis (the same site resolveAssetThumb/cookDetailFor/
        // activity above are already filled at), so a raise site can grey
        // its own control + explain when its target is closed rather than
        // opening it (R1: nothing opens a panel except the Window menu).
        // As of Task 7 all four are independent reads of four real, separate
        // panel ids (`AssetBrowser`/`AssetGraph`/`AssetStatus`/`Problems`) --
        // the first three aliased ONE `PanelId::Assets` while the three views
        // were lenses of a single window, and could only ever read
        // identically; now any of them can be closed while the others are
        // open, which is exactly what makes these gates load-bearing.
        bool browserOpen = false, graphOpen = false, statusOpen = false, problemsOpen = false;

        // T5 s7.1/s7.6: the gates + a dry-run PlanAssetOp for one request,
        // answered by the host. "" = the request would run; otherwise the
        // first refusal's reason (the disabled verb's tooltip, the rename
        // box's hint). Unset (no host): the row-menu verbs, the page pencil
        // and the Rename modal read it as "unavailable"; the inline box still
        // commits, because RunAssetOp re-plans and refuses on its own.
        std::function<std::string(const AssetOpRequest&)> fileOpRefusal;   // T5: s7.1 gates + dry-run; "" = runs
    };

    // The unified Create menu's entries (spec s7), spelled ONCE and shared
    // by the toolbar's `+ Create` popup and every row's context-menu
    // "Create" submenu -- the invariant ("no creation path may bypass
    // CreateAssetRequest") is only cheap to hold if there is one list.
    //
    // `enabled` was the only difference between the two call sites while
    // Mesh/Sprite/Scene had no dialog fields to land on (Task 12): the
    // toolbar's entries went live then, the row context menu's stayed
    // disabled. Both are live as of Task 13 -- kept as a parameter rather
    // than collapsed to a bare call so a future producer (Plan 3's graph
    // pin-drag) can still gate itself the same way without a third copy
    // of this list.
    //
    // `subject` is the asset the menu was raised FROM (Unreal parity): a
    // row's own Create submenu passes that row, the toolbar's `+ Create` the
    // selection, empty space null. "Material Instance..." raised from a
    // material names it as the parent (T3-D4); "Sprite..." raised from a
    // texture names it as the source texture (T3-D5). Both ride
    // `createPrefillParent` (CreatePrefillFor); from anything else it is nil
    // and the dialog opens with an empty picker. No default: every producer
    // states its subject.
    void DrawCreateMenuEntries(AssetPanelActions& actions, bool enabled,
                               const AssetPanelEntry* subject);
    // `anchor` = the "+ Create" button (LastItemAnchor right after it): the
    // menu opens under it (node-page phase s4.4).
    void DrawCreateMenu(AssetPanelActions& actions, const PopupAnchor& anchor,
                        const AssetPanelEntry* subject);
    // The material a "Material Instance..." raised from `e` derives from:
    // `e` itself when it is a material (a base or an instance -- an
    // instance's own instance is a valid chain), nil otherwise or for null.
    [[nodiscard]] Arcane::Guid InstanceParentFor(const AssetPanelEntry* e);
    // The texture a "Sprite..." raised from `e` is cut from: `e` itself when
    // it is a texture, nil otherwise or for null (T3-D5).
    [[nodiscard]] Arcane::Guid SpriteTextureFor(const AssetPanelEntry* e);
    // A create of `kind` raised from `subject`: the one asset-valued prefill
    // that kind takes (CreateAssetRequest::prefillParent) -- a Material
    // Instance's parent, a Sprite's texture -- nil for every other kind.
    [[nodiscard]] Arcane::Guid CreatePrefillFor(CreateAssetKind kind, const AssetPanelEntry* subject);

    // Panel-split spec s7.2 (Task 3): today's Reveal sequence (the
    // Unreferenced card's own click handler, pre-split), extracted to a
    // free function so the host's `revealInBrowse` consumer can run it
    // without one panel reaching into a sibling's state -- clears search
    // and the kind filter in BOTH places (state mirror + model), walks
    // `guid`'s folder ancestry forcing every group open in both places,
    // forces the derived fold open when `foldedUnder` is valid, then
    // selects. A no-op when `guid` no longer resolves to an entry (the
    // action may be consumed a frame after it was raised, and the model
    // can have moved on in between). `state` is the Asset Browser's own
    // state mirror; only the HOST calls this (action consumption), so no
    // panel ever reaches into a sibling's state.
    void RevealAssetInBrowser(AssetBrowserPanelState& state, AssetPanelModel& model,
                              const Arcane::Guid& guid);

    // T5 s7.8: the row menu's "Move to..." refusal -- ONLY the refusals that
    // do not depend on a destination (the Move to... modal re-checks every
    // destination it is pointed at and carries THAT refusal inline). One Move
    // dry-run per selected guid, each aimed at the asset's OWN Content-relative
    // folder, so the planner's "already there" arm skips the clash check while
    // the source/diag/plugin/engine scheme refusals, missing-on-disk and a
    // missing .meta still fire. An asset outside the game mount (or with no
    // model entry) gets "" and still refuses by its scheme. First non-empty
    // reason wins; "" = the verb is enabled. A .gltf's companion refusals
    // (a ../ URI, a shared buffer) are left to the modal.
    [[nodiscard]] std::string MoveVerbRefusal(const std::vector<Arcane::Guid>& selection,
                                              const AssetPanelModel& model,
                                              const std::function<std::string(const AssetOpRequest&)>& refusal);

    // ---- The cross-panel helper set (Tasks 4-6, homed here in Task 7) -----
    // Eight helpers that more than one asset panel calls. Tasks 4-6 promoted
    // each one's LINKAGE here (out of AssetsPanel.cpp's anonymous namespace,
    // whose internal linkage hid it from every other TU) while leaving the
    // BODY where it was, because AssetsPanel.cpp still existed and still
    // called most of them. Task 7 deletes that file, so every body below now
    // lives in AssetPanelCommon.cpp -- the destination ruled for a helper
    // with two or more calling TUs, which each of these eight has (the
    // per-helper caller census is in the Task 7 report). A helper with
    // exactly ONE calling TU would have moved into that TU instead and lost
    // its declaration here; none of the eight qualified.

    // The project's recorded boot scene as a guid -- see the definition's
    // own comment (AssetPanelCommon.cpp) for the full rationale. Nil for a
    // null project or an empty/unparseable bootScene.
    Arcane::Guid BootSceneGuid(const Arcane::Project* project);

    // Every Scene entry, name-sorted (ties broken on mount path) -- see the
    // definition's own comment (AssetPanelCommon.cpp): the Status panel's
    // Scenes rollup and the Graph panel's focus combo share this ONE list,
    // in this ONE order.
    std::vector<const AssetPanelEntry*> ScenesByName(const AssetPanelModel& model);

    // The unified asset peek tooltip (spec s8) -- thumb, name, kind/subkind/
    // instance pills, mount path, cook state, guid, and (Graph only) an
    // edge-summary line. See the definition's own comment
    // (AssetPanelCommon.cpp) for `forceShow`/`withEdgeSummary`.
    void DrawAssetPeekTooltip(const AssetPanelModel& model, const AssetPanelServices& services,
                              const Arcane::Guid& guid, bool forceShow = false,
                              bool withEdgeSummary = false);

    // Resolve + route a double-click / Enter-open -- see the definition's
    // own comment (AssetPanelCommon.cpp) for the exact routing (a scene goes
    // through `actions.openScene`, everything else through `docs`). A
    // Browser row's double-click and the Graph panel's node double-click both
    // call this, one copy.
    void OpenAssetRow(const AssetPanelEntry& e, const Arcane::Project* project,
                      DocumentHost& docs, AssetPanelActions& actions);

    // The unified asset context menu's ITEMS (spec s6) -- see the
    // definition's own comment (AssetPanelCommon.cpp) for why this carries
    // no popup bracket of its own. A Browser row's context menu and the
    // Graph panel's node context menu both call this, one copy.
    void DrawAssetMenuItems(AssetPanelActions& actions, const AssetPanelEntry& e,
                            bool kindSpecific, const AssetPanelServices& services);

    // Source entries, name-sorted -- Graph focus combo lists these under a
    // "Source" heading so a .cpp's include neighborhood is a one-pick scope.
    std::vector<const AssetPanelEntry*> SourcesByName(const AssetPanelModel& model);

    // Materials-only subkind pill text (spec s3.1/s6) -- see the
    // definition's own comment (AssetPanelCommon.cpp). A Browser row's pill,
    // the Asset page's pill and a Graph node's body pill all read this
    // same text.
    const char* SubkindPillText(const AssetPanelEntry& e);

    // CookState-to-display-string (spec s6/s8: "Cooked"/"Queued"/"Refused"/
    // "Unknown") -- the Asset page's cook row and DrawAssetPeekTooltip's
    // own cook line format the same CookState the same way.
    const char* CookStateLabel(CookState cook);

    // AssetPill's own width, WITHOUT drawing it (EditorWidgets.cpp's
    // AssetPill, 12px text plus its two FramePadding.x cheeks) -- a caller
    // that positions a pill by hand needs the width one item early to
    // budget an ellipsis against it. The Graph panel's node chrome and the
    // Status panel's attention card both call it.
    float PillWidth(const char* text);

    // ---- The shared bottom-bar skeleton (panel-split spec s9.2, Task 7) ---
    // All three panels end in the same 24px band: a hairline divider, LEFT =
    // the panel's own context line, RIGHT = one glanceable fact. Only the two
    // ends differ, so the skeleton and the digest chip are spelled ONCE here
    // and each panel supplies its own text -- three hand-copied bars is
    // exactly the drift the rest of this header already refuses.

    // What BeginAssetPanelBottomBar hands back: whether the band is drawable
    // at all this frame, plus the two layout values a right-aligned slot
    // needs (both invariant inside the band, so they are measured once).
    struct AssetPanelBottomBar
    {
        bool  visible    = false;   // false => draw nothing, but still End
        float rightEdgeX = 0.0f;    // content-region right edge, in window space
        float padY       = 0.0f;    // top pad that vertically centres one text line
    };

    // Open the bottom-bar child, paint its divider, and park the cursor where
    // the left context line goes. ALWAYS pair with EndAssetPanelBottomBar --
    // including when `visible` comes back false (BeginChild's own contract).
    // The caller reserved this band's height by ending its body child at
    // `-kAssetPanelBottomBarHeight`.
    AssetPanelBottomBar BeginAssetPanelBottomBar(const char* id);
    void EndAssetPanelBottomBar();

    // The refused count's look, shared by the health digest and the Status
    // panel's refused tile (node page phase s6.7): amber + the triangle only
    // when something actually refused; at zero, dim "0 refused" and a Text-
    // coloured tile icon. A negative count reads as 0.
    struct RefusedStyle
    {
        bool        alarm = false;   // refused > 0
        std::string text;            // ICON_LC_TRIANGLE_ALERT " N refused" when alarm, else "0 refused"
        ImVec4      color{};         // Theme::kAmber when alarm, else Theme::kTextDim
        int         tileVariant = 0; // StatTile variant: 1 when alarm, else 0
    };
    [[nodiscard]] RefusedStyle DigestRefusedStyle(int refused);

    // The health-digest chip, right-aligned inside an open bottom bar:
    // "N refused" (amber with the triangle only when N > 0, DigestRefusedStyle)
    // + dim "- N cooking - N unused", drawn as two flush
    // segments, with a single-hit-target click-through that raises
    // `actions.showStatus`. The counts ALWAYS render (spec s7.3: information
    // first, the chip never disappears); only the click goes inert when
    // `services.statusOpen` is false, with a tooltip explaining why. Drawn by
    // the Browser and Graph panels; Status does not chip itself.
    void DrawAssetPanelHealthDigest(const AssetPanelBottomBar& bar, const AssetPanelModel& model,
                                    const AssetPanelServices& services, AssetPanelActions& actions);

    // Toolbar / bottom bar band heights (spec s11.2's values table:
    // "toolbar wells / bottom bar | 24px / 24px"). The default ImGui
    // frame (Inter 16px body over the theme's untouched FramePadding.y=3,
    // EditorTheme.hpp's own comment) stands 22px tall; bumping
    // FramePadding.y to 4 for just the toolbar row (pushed/popped around
    // its controls) is what closes the last 2px to the pinned 24.
    ARC_CONSTANT("base px; drawn as Ui::Px(base) (s16.11)")
    inline constexpr float kAssetPanelToolbarFramePadY = 4.0f;
    ARC_CONSTANT("base px; drawn as Ui::Px(base) (s16.11)")
    inline constexpr float kAssetPanelBottomBarHeight  = 24.0f;
    // 2026-09-07 fix (mock parity, automation-measured): the vertical
    // gap between the toolbar row's bottom edge and the Browse body's
    // top edge, pixel-scanned off `OptionBC-Browse-FINAL.png` (7px of
    // pure background between the toolbar's own bottom border and the
    // body's own top border -- 61->69 border-to-border at the mock's
    // native resolution). No §5/§11.2 value was previously pinned for
    // this seam -- see DrawAssetBrowserPanel's own comment for why it had
    // silently collapsed to 0px live. Applied by the Browser and Graph
    // panels; Status has no toolbar to gap from (spec s9.1).
    ARC_CONSTANT("base px; drawn as Ui::Px(base) (s16.11)")
    inline constexpr float kAssetPanelToolbarBodyGapPx = 7.0f;

    // The Task 10 (spec s6/s11.2) row pitch that lived here is now
    // TableRowHeight() (Widgets/EditorWidgets.hpp): editor.ui.tableRowHeight
    // at the UI scale (settings S6-28), one definition for the Browser's
    // tables, the Status panel's Unreferenced card and RowWithThumb.

    // Task 8 dedupe: the "no project" body message, spelled identically at
    // all three panels' `if (!project)` guard (DrawAssetBrowserPanel/
    // DrawAssetGraphPanel/DrawAssetStatusPanel) -- one string three ways to
    // drift was exactly the kind of copy this header already refuses for
    // the bottom-bar skeleton and the create menu.
    void DrawAssetPanelNoProjectMessage();
}
