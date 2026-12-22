#pragma once

// TextDocument (text editor spec s5.3): the EditorDocument for every text file
// without a dedicated Arcane editor. Identity is the CANONICAL PATH
// (GetFinalPathNameByHandleW): an asset's Guid is only a lookup into it. Bytes
// decode through Text::DecodeFile -- UTF-8 (+/- BOM), UTF-16 LE/BE with a BOM,
// and Windows-1252 on request (Reopen with Encoding). Invalid UTF-8, invalid
// UTF-16 or binary content opens READ-ONLY with its raw bytes, so saving can
// never corrupt it. The document draws a banner strip over one TextEditorView.
//
// Model() / View() are the canonical accessors of the PRIMARY model and view
// (TE4-17's split adds a secondary view); Buffer() is the primary model's
// buffer. ShowNote() is the document's one note channel.

#include "Documents/EditorDocument.hpp"
#include <Arcane/Text/Core/FileCodec.hpp>
#include <Arcane/Text/Syntax/HighlightCache.hpp>
#include <Arcane/Text/Syntax/StyleLine.hpp>
#include "TextEditor/Document/TextChangeClassifier.hpp"
#include "TextEditor/Document/TextFileIO.hpp"
#include "TextEditor/TextActions.hpp"
#include "TextEditor/TextSettings.hpp"
#include "TextEditor/View/GutterOverlays.hpp"
#include "TextEditor/View/TextAreaOverlays.hpp"
#include "TextEditor/View/FindBar.hpp"
#include "TextEditor/View/TextClipboard.hpp"
#include "TextEditor/View/TextEditorView.hpp"
#include "TextEditor/View/TextModel.hpp"

#include <Arcane/Config/Settings.hpp>
#include <Arcane/Guid.hpp>

#include <cstdint>
#include <expected>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace Arcane::Editor
{
    class TextDocument;
    class TextSyntaxService;

    enum class TextReadOnlyReason : std::uint8_t { None, InvalidUtf8, InvalidUtf16, Binary, Locked };

    enum class TextBannerKind : std::uint8_t
    {
        None,
        ReadOnlyContent,    // invalid UTF-8 / invalid UTF-16 / binary
        SaveFailed,
        SaveReadOnly,       // D14: the read-only attribute, VCS-worded
        SaveAccessDenied,   // an ACL denial: the same banner without the remove option
        SaveInUse,          // a sharing violation
        SaveHolders,        // a replace would detach a writer
        SaveRecovery,       // a ReplaceFileW partial failure
        SaveEncodeError,    // the document's encoding cannot hold a character (Text::EncodeError)
        ChangedOnDisk,      // a dirty document's file changed: Reload / Keep mine
        DeletedOnDisk,      // the file is gone: Save recreates it
        Locked,             // TE6-12 (spec s5.4): a file with a dedicated editor, opened as text read-only
    };

    enum class TextBannerAction : std::uint8_t
    {
        ReopenAs1252, Retry, Dismiss, SaveAs, RemoveReadOnlyAndSave, ConfirmRemoveReadOnly, OverwriteInPlace, SaveAnyway, Cancel,
        SaveAsUtf8,   // SaveEncodeError: the same file in UTF-8 (finding 2.12)
        Reload, KeepMine,   // ChangedOnDisk (TE2-17)
        EnableEditing,      // TE6-12: lifts the dedicated-editor lock (only while the Locked banner is up)
    };

    struct TextBanner
    {
        TextBannerKind kind = TextBannerKind::None;
        std::string    message;
        bool           overwriteInPlaceAvailable = false;
        bool           confirmingRemoveReadOnly = false;   // the second step of Remove read-only and save
    };
    // The buttons a banner offers, in order. Pure.
    [[nodiscard]] std::vector<TextBannerAction> BannerActions(const TextBanner& banner);
    [[nodiscard]] const char* BannerActionLabel(TextBannerAction action);
    // The UI label of an encoding ("UTF-8", "UTF-8 with BOM", "UTF-16 LE",
    // "UTF-16 BE", "Windows-1252"). The stable id is Text::EncodingId.
    [[nodiscard]] const char* EncodingLabel(Text::TextEncoding encoding);

    // Text::DecodeFile that also HOLDS an incomplete UTF-16 tail: a trailing lone high
    // surrogate (2 or 3 bytes of a 4-byte pair) or a stray byte is left out of the text
    // and reported through heldBytes, as CompleteTailLength does for appended tails.
    // Every path that decodes a whole file (open, reopen, reload) calls this, never
    // Text::DecodeFile directly.
    [[nodiscard]] Text::DecodedText DecodeHolding(std::string_view bytes, const Text::DecodeOptions& options);

    struct TextDocumentServices
    {
        std::function<Arcane::Guid(const std::filesystem::path&)> peekGuid;       // the asset id when the file is one
        // Why a read-only file is probably read-only (TE6's VcsProbe). Null = "it may be under version control".
        std::function<std::string(const std::filesystem::path&)>  readOnlyReason;
        std::function<void(TextDocument&)>                       requestSaveAsPath;  // opens a Save As dialog that calls SaveAs
        std::function<void(TextDocument&)>                       identityChanged;    // DocumentHost re-keys the canonical path
        // Finding 2.16: true when ANOTHER open document holds `canonicalTarget` (the app
        // focuses that tab); SaveAs then refuses before writing. Null = never.
        std::function<bool(TextDocument&, const std::filesystem::path& canonicalTarget)> saveAsTargetOpenElsewhere;
        const SaveFileOps*                                       saveOps = nullptr;  // null = the real Win32 calls
        std::function<double()>                                  now;                // seconds; null = steady clock
        // After EVERY successful Save / SaveAs (Retry, Save anyway, Overwrite in
        // place, Remove read-only and save included), never after a refused one.
        // D-R7: assigned ONLY by TE6-12's ComposeTextAfterSave (grammar reload +
        // asset reload chained there); no other code assigns it.
        std::function<void(TextDocument&)>                       afterSave;
        TextClipboard                                            clipboard = ImGuiTextClipboard();   // tests inject a fake
        // TE3-30: the editor's syntax service. Null = no highlighting: Highlight() returns nullptr,
        // SetLanguage is a no-op and TE4's language picker lists Plain Text only.
        TextSyntaxService*                                       syntax = nullptr;
    };

    class TextDocument final : public EditorDocument, public TextActionTarget
    {
    public:
        // Null with `error` set: missing or unreadable, or above editor.text.openMaxMB.
        static std::unique_ptr<TextDocument> Open(const std::filesystem::path& path, TextDocumentServices services,
                                                  std::string& error);

        const std::string& Title() const override { return m_title; }
        Arcane::Guid AssetGuid() const override { return m_guid; }
        bool Dirty() const override;
        bool Save() override;
        SaveGestureResult RequestSave() override;
        bool WindowFocused() const override { return m_windowFocused; }
        // While the view owns the keyboard this document answers the shared verbs itself (spec s7).
        bool OwnsSharedVerbs() const override { return m_view && m_view->KeyboardActive(); }
        // Undo/redo on THIS document's history; cut/copy/paste per cursor; close. Public for tests.
        void ApplySharedVerbs(const TextSharedVerbs& verbs, bool& requestClose);
        void Draw(bool& requestClose) override;
        void NoteMoved(const std::filesystem::path& newPath) override;
        void NoteReopened() override;
        void Tick(double dt) override;           // polls the disk every editor.text.watchPollSeconds

        // One look at the file (TE2-17). Growth whose old bytes are unchanged (Appended) is
        // acted on at once: the tail's complete characters are appended (an incomplete
        // trailing unit waits on disk for the next poll). A truncation, rewrite, deletion
        // or recreation acts once it has SETTLED (D-R10): two consecutive polls see the
        // same stamp, or the file only grew past the end the first sighting saw, or
        // editor.text.follow.maxDebounceMs has passed (a writer may be mid-way through
        // replacing the file). Stats the CANONICAL path. Public for tests.
        void PollDisk();
        // Reread the file as one undoable transaction, cursors kept by line/col.
        // Deliberately non-virtual: TE6-7's EditorDocument virtual is
        // ReloadFromExternalChange(), so this never hides it.
        void ReloadFromDisk();
        void KeepMine();
        // Appends taken from disk since open (no undo entry each; TE6's Follow reads it).
        [[nodiscard]] std::uint64_t AppendCount() const noexcept { return m_appendCount; }

        [[nodiscard]] std::filesystem::path CanonicalPath() const override { return m_canonical; }
        // Go to `at` (0-based row, BYTE column) -- spec s9; CANON B8: the one
        // go-to-point of an open text document (TE7-9's FileOpener calls it).
        // The row clamps to the last row and the column to that row's byte
        // length; every cursor collapses into one there (no text change, no
        // undo entry), centred in the primary view. TE4-13 extends the body to
        // unfold a fold that hides the target.
        void GoTo(Text::Point at);
        // DocumentHost::OpenAt's hook: GoTo, then focus the primary view.
        void RevealPoint(std::uint32_t row, std::uint32_t col) override;
        [[nodiscard]] const std::filesystem::path& Path() const noexcept { return m_path; }
        [[nodiscard]] const std::string& WindowLabel() const noexcept { return m_windowLabel; }
        // The PRIMARY model and view (canonical accessors).
        // TE4-11: the find bar. Built in InitAfterLoad, so valid for every opened document.
        [[nodiscard]] FindBarModel& FindBar() noexcept { return *m_find; }
        [[nodiscard]] FindBarUiState& FindBarUi() noexcept { return m_findUi; }
        [[nodiscard]] FindBarFrame MakeFindFrame();
        // The current grammar (TE3-30 keeps it in the highlight cache); null before the cache exists.
        [[nodiscard]] Text::GrammarSnapshot Grammar() const { return m_highlight ? m_highlight->Grammar() : Text::GrammarSnapshot{}; }
        [[nodiscard]] TextModel& Model() noexcept { return *m_model; }
        [[nodiscard]] const TextModel& Model() const noexcept { return *m_model; }
        [[nodiscard]] TextEditorView& View() noexcept { return *m_view; }
        // The primary model's buffer.
        [[nodiscard]] Text::TextBuffer& Buffer() noexcept { return m_model->buffer; }
        [[nodiscard]] const Text::TextBuffer& Buffer() const noexcept { return m_model->buffer; }
        [[nodiscard]] Text::TextEncoding Encoding() const noexcept { return m_encoding; }
        [[nodiscard]] bool ReadOnly() const noexcept { return m_readOnlyReason != TextReadOnlyReason::None; }
        [[nodiscard]] TextReadOnlyReason ReadOnlyReason() const noexcept { return m_readOnlyReason; }
        [[nodiscard]] const TextBanner& Banner() const noexcept { return m_banner; }
        [[nodiscard]] const std::string& Note() const noexcept { return m_note; }
        // The one note channel: a quiet line over the view with a Dismiss button. "" clears.
        void ShowNote(std::string note) { m_note = std::move(note); }
        [[nodiscard]] const SyncedFileState& Synced() const noexcept { return m_synced; }

        // Re-decode the file as `encoding` (spec s3.5) into the SAME buffer;
        // refused while dirty. Undo history is cleared (and a note says so): the
        // old text was decoded under another encoding. The choice is kept for
        // reloads (and TE6 remembers it per file).
        bool ReopenWithEncoding(Text::TextEncoding encoding);
        void ApplyBannerAction(TextBannerAction action);
        // Writes to `target` and makes it this document's file (identity re-keyed).
        // With `encoding`, writes in it and makes it the document's encoding (2.12).
        // Refused, with a note, when another tab holds `target` (2.16).
        bool SaveAs(const std::filesystem::path& target, std::optional<Text::TextEncoding> encoding = std::nullopt);
        // The file was changed by someone else just now (TE2-17 calls it): a save
        // within editor.text.recentWriteSeconds asks before replacing.
        void NoteExternalWrite();
        void SetFollow(bool follow) noexcept { m_follow = follow; }   // TE6's Follow toggle
        [[nodiscard]] bool Follow() const noexcept { return m_follow; }
        // TE6 (spec s5.4): Open as Text on an asset with a dedicated editor opens locked.
        // The Locked banner ("'<name>' has its own editor. This view is read-only.",
        // Enable editing) rises with the lock and clears with it; a save, disk or
        // content banner already up keeps the strip until it is answered.
        void SetReadOnlyLock(bool locked);
        // Spec s5.4: the Locked banner's button, callable directly. True when
        // the dedicated-editor lock is gone afterwards (the content may still
        // be read-only for its own reason: invalid UTF-8, binary).
        bool EnableEditing();
        [[nodiscard]] bool LockedByDedicatedEditor() const noexcept { return ReadOnlyReason() == TextReadOnlyReason::Locked; }

        // The document's highlight cache (TE4: brackets, marker folds, status strip); null without a syntax service.
        [[nodiscard]] Arcane::Text::HighlightCache* Highlight() noexcept { return m_highlight.get(); }
        // TE4's language picker: switches the grammar (TE4 records the choice in
        // editor.text.languageByExtension with SetLanguageOverride). No-op without a syntax service.
        void SetLanguage(std::string_view grammarName);
        // Once per frame, before any view draws, with the union of this document's
        // views' visible BUFFER rows (split views share the cache; TE4-17 widens the union).
        void UpdateHighlight(std::uint32_t firstVisibleRow, std::uint32_t lastVisibleRow);

        // Rev-2 A10: called before the first buffer change of every path that changes the
        // buffer from outside a view's input step (Reopen with Encoding, the save
        // transforms, a reload, a Follow append, convert line endings). Runs the one
        // installed hook; empty-safe. TE5a-22 subscribes the vim adapter (an open Insert
        // transaction ends first, finding 5a.7); nothing in TE2-TE4 subscribes.
        void NotifyOutsideChange() { if (m_outsideChange) m_outsideChange(); }
        void SetOutsideChangeHook(std::function<void()> hook) { m_outsideChange = std::move(hook); }

        // TE4-24 (spec s7): runs one text.* row on the view through TextCommands; the shortcut
        // dispatch (DispatchTextActions) and spec 2's palette both come here.
        void RunTextAction(TextAction action) override;
        // The context every TextCommands run on this document uses: the view's provider (typing,
        // baseline keys), RunTextAction, and TE5's vim layer. `rerun` = the action a Yes to the
        // cursor question re-runs; none = a refused count is reported as a note.
        [[nodiscard]] Text::EditContext MakeEditContext(TextModel& model, std::optional<TextAction> rerun = std::nullopt);
        // A command stopped at editor.text.maxCursors: how many cursors it asked for.
        [[nodiscard]] std::optional<std::size_t> PendingCursorQuestion() const noexcept
        {
            return m_cursorQuestion ? std::optional<std::size_t>(m_cursorQuestion->count) : std::nullopt;
        }
        void AnswerCursorQuestion(bool yes);

        // Tests only: called first thing in InitAfterLoad with the model and view it sees.
        static std::function<void(TextModel*, TextEditorView*)>& InitAfterLoadProbeForTest();

    private:
        TextDocument(std::filesystem::path path, std::filesystem::path canonical, TextDocumentServices services);
        // D-R2: THE place every member or overlay that needs Buffer(), View() or the
        // model is built -- never the constructor or a member initialiser (m_model and
        // m_view do not exist until Open creates them). Open calls it once, after both
        // exist and AdoptDecoded ran; a later path that rebuilds the model or the view
        // calls it again. TE3-30, TE4-11/14/15/17/18/22 and TE6 append to its body.
        void InitAfterLoad();
        // Encoding, content read-only state, the banner and the synced fingerprint
        // from one decode of `read` (the text itself is already in the buffer). The
        // synced state stops `heldBytes` short of the file's end (rev-2 T1: TE1-11's
        // held odd UTF-16 byte is read back by the next poll as an appended tail).
        void AdoptDecoded(const ReadOutcome& read, Text::TextEncoding encoding, Text::ReadOnlyReason readOnly,
                          std::size_t heldBytes);
        // editor.text.defaultLineEnding (ToDecodeOptions) + the Reopen with Encoding choice.
        [[nodiscard]] Text::DecodeOptions CurrentDecodeOptions() const;
        void SyncFrom(std::string_view bytes, const FileStamp& stamp);
        void Retitle();
        void RecomputeReadOnly();
        [[nodiscard]] TextBanner LockBanner() const;   // TE6-12: the Locked banner for this file
        void DrawBanner();
        // `as`: write in that encoding and adopt it on success (SaveAsUtf8).
        bool SaveWith(SaveMode mode, std::optional<Text::TextEncoding> as = std::nullopt);
        // Save As by `mode` (the banner buttons of a failed Save As route here: they save to
        // the pending target, never to the original file).
        bool SaveAsWith(const std::filesystem::path& target, SaveMode mode, std::optional<Text::TextEncoding> as);
        // A banner button's save: to the pending Save As target when the banner came from a
        // failed Save As, else to this document's own file.
        void SaveByRoute(SaveMode mode, std::optional<Text::TextEncoding> as);
        // A failed Save As leaves its banner pointing at this target + requested encoding.
        struct PendingSaveAs
        {
            std::filesystem::path             target;   // canonical key (the typed path for a new file)
            std::optional<Text::TextEncoding> as;
        };
        std::optional<PendingSaveAs> m_pendingSaveAs;
        // `bytes` is the whole file as written (body + the held UTF-16 tail, `heldLen`
        // bytes); `encoding` is adopted on success, before the stamp is synced.
        bool HandleSaveOutcome(const SaveOutcome& out, const std::string& bytes, std::size_t heldLen,
                               Text::TextEncoding encoding, const std::filesystem::path& target);
        // The save transforms (one undo step each), then Text::EncodeFile in `encoding`.
        [[nodiscard]] std::expected<std::string, Text::EncodeError> EncodeForSave(Text::TextEncoding encoding);
        [[nodiscard]] std::string EncodeErrorMessage(const Text::EncodeError& error, Text::TextEncoding encoding) const;
        // Adopts `encoding` after a successful save in it; says so when it changed.
        void AdoptSavedEncoding(Text::TextEncoding encoding, const std::filesystem::path& target);
        [[nodiscard]] std::string ReadOnlyReasonText() const;
        [[nodiscard]] std::string HoldersMessage(const std::string& name, const std::vector<FileHolder>& holders) const;
        [[nodiscard]] bool RecentExternalWrite() const;
        [[nodiscard]] double Now() const;
        [[nodiscard]] std::string Name() const;
        [[nodiscard]] std::uint64_t MaxOpenBytes() const;

        // ---- external changes (TE2-17, spec s3.5, s5.3, D-R10) ----
        // What one poll saw (ObserveDisk): the classification, and for Appended the
        // window behind the synced end plus every byte past it.
        struct DiskObservation
        {
            DiskChange  change = DiskChange::None;
            std::string window;       // [AppendWindowStart(synced size), synced size)
            std::string tail;         // [synced size, now.size): complete characters or not
            bool        splitsCrLf = false;
        };
        [[nodiscard]] DiskObservation ObserveDisk(const FileStamp& now) const;
        // Rev-2 T1: Appended, but no complete character yet (a held odd UTF-16 byte, a
        // writer mid-unit): nothing has changed for the buffer.
        [[nodiscard]] bool PartialTailOnly(const DiskObservation& seen) const;
        // A change the buffer has not taken in: not None, not our own save, not only a
        // partial character.
        [[nodiscard]] bool UnseenChange(const DiskObservation& seen) const;
        void ActOnDisk(const DiskObservation& seen, const FileStamp& now);
        void AppendTail(std::string_view window, std::string_view tail, const FileStamp& now);
        // D-R10: has the replacement seen at `now` settled? Two agreeing polls, growth
        // only past the pending end, or editor.text.follow.maxDebounceMs since the first sighting.
        bool ReplacementSettled(const FileStamp& now);
        // HashBytes of the 4 KB before `stamp`'s end as the file holds them NOW.
        [[nodiscard]] std::optional<std::uint64_t> WindowHashBefore(const FileStamp& stamp) const;
        void ClearDiskBanner();   // the ChangedOnDisk / DeletedOnDisk banner and m_bannerAck, once the buffer took the change
        // A banner a save raised (its buttons save, or it reports a refused save). A poll's
        // disk banner never replaces one (fix round 1, M1).
        [[nodiscard]] static bool IsSaveBanner(TextBannerKind kind);
        // The pending replacement, the banner stamp and the failed-reload stamp: all of them
        // describe one file's disk states (NoteMoved, a Save As to another file).
        void ResetSettleState();
        // D-R10 (Review Focus F1 c): before a save of a CLEAN buffer to its own file, take
        // in any external change it has not seen (an append lands, a replacement not yet
        // settled reloads), so Ctrl+S never writes old text over a writer's lines.
        void TakeInUnseenChange();

        std::filesystem::path             m_path;
        std::filesystem::path             m_canonical;
        TextDocumentServices              m_services;
        Arcane::Guid                      m_guid;
        std::string                       m_title;
        std::string                       m_windowLabel;
        std::string                       m_labelId;          // "###textdoc_<hash of the opening canonical path>": the dock slot holds across moves
        std::string                       m_canonicalUtf8;
        std::unique_ptr<TextModel>        m_model;            // created once by Open; never replaced
        std::unique_ptr<TextEditorView>   m_view;
        // ---- text.* dispatch (TE4-24) ----
        struct CursorQuestion { TextAction action; std::size_t count; };
        std::optional<CursorQuestion>     m_cursorQuestion;
        bool                              m_cursorsGranted = false;   // true while a confirmed action re-runs
        // TE4-9: the text area's extras. Declared after m_model and m_view; attached in InitAfterLoad.
        // TE4-18 switches the indent width to the document's own indentation.
        // TE4-11: destroyed first of these (declared after m_model / m_view): its destructor unregisters
        // its anchors from the buffer the primary model owns. Built in InitAfterLoad (D-R2).
        std::unique_ptr<FindBarModel> m_find;
        FindBarUiState m_findUi;
        SearchHighlightOverlay m_searchOverlay{ [this]
        {
            return m_find ? MatchHighlights{ m_find->VisibleMatches(), m_find->ActiveMatch() } : MatchHighlights{};
        } };
        TextAreaOverlay m_areaOverlay{ [] { return static_cast<std::uint32_t>(Arcane::Settings<TextSettings>().tabSize); } };
        std::unique_ptr<FoldGutterOverlay> m_foldOverlay;   // TE4-12: created in InitAfterLoad (needs the model)
        Text::TextEncoding                m_encoding = Text::TextEncoding::Utf8;
        std::optional<Text::TextEncoding> m_forcedEncoding;   // the Reopen with Encoding choice
        TextReadOnlyReason                m_contentReadOnly = TextReadOnlyReason::None;
        TextReadOnlyReason                m_readOnlyReason = TextReadOnlyReason::None;
        bool                              m_locked = false;
        SyncedFileState                   m_synced;
        // The raw bytes past the synced end as last seen: TE1-11's held UTF-16 tail at open,
        // or a partial character a poll saw (TE2-17). Every save writes them back after the
        // body; an append that consumes them replaces them with what is still partial.
        std::string                       m_heldRaw;
        TextBanner                        m_banner;
        std::string                       m_note;
        bool                              m_windowFocused = false;
        std::function<void()>             m_outsideChange;    // rev-2 A10: empty until TE5a-22 subscribes
        std::optional<double>             m_lastExternalWrite;
        bool                              m_follow = false;
        bool                              m_aclNoteShown = false;
        std::optional<FileStamp>          m_pendingStamp;        // a replacement seen, not yet settled
        std::optional<std::uint64_t>      m_pendingWindowHash;   // WindowHashBefore(m_pendingStamp) when it was seen
        double                            m_pendingSince = 0.0;  // Now() at the first sighting: the maxDebounceMs cap counts from here
        std::optional<FileStamp>          m_bannerAck;           // the disk state the dirty / deleted banner showed (D-R10); m_synced is untouched by banners
        double                            m_pollElapsed = 0.0;
        std::uint64_t                     m_appendCount = 0;
        std::optional<FileStamp>          m_reloadFailedAt;      // the disk state a failed reload last said so for (M2)

        // ---- syntax highlighting (TE3-30, spec s4.4/s4.5) ----
        // Declared AFTER m_model and m_view: they die first, before the buffer the adapter
        // reads and the view whose colour function calls into them.
        void InitHighlight();                     // once, from InitAfterLoad (D-R2); no-op without a syntax service
        void UpdateHighlightForViews();           // the union of the views' visible rows -> UpdateHighlight
        bool SyntaxRowColors(std::uint32_t row, std::vector<ViewColorRun>& out);   // the view's RowColorRunsFn
        std::string FirstLineForDetection();

        std::unique_ptr<Arcane::Text::BufferHighlightText> m_highlightText;
        std::unique_ptr<Arcane::Text::HighlightCache>      m_highlight;
        std::uint64_t                                      m_grammarGeneration = 0;
        std::vector<Arcane::Text::StyledSpan>              m_spans;   // reused across rows
    };
}
