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
#include "TextEditor/Document/TextChangeClassifier.hpp"
#include "TextEditor/Document/TextFileIO.hpp"
#include "TextEditor/View/TextEditorView.hpp"
#include "TextEditor/View/TextModel.hpp"

#include <Arcane/Guid.hpp>

#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace Arcane::Editor
{
    class TextDocument;

    enum class TextReadOnlyReason : std::uint8_t { None, InvalidUtf8, InvalidUtf16, Binary, Locked };

    enum class TextBannerKind : std::uint8_t
    {
        None,
        ReadOnlyContent,   // invalid UTF-8 / invalid UTF-16 / binary
        SaveFailed,
    };

    enum class TextBannerAction : std::uint8_t { ReopenAs1252, Retry, Dismiss };

    struct TextBanner
    {
        TextBannerKind kind = TextBannerKind::None;
        std::string    message;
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
        std::function<Arcane::Guid(const std::filesystem::path&)> peekGuid;   // the asset id when the file is one
    };

    class TextDocument final : public EditorDocument
    {
    public:
        // Null with `error` set: missing or unreadable, or above editor.text.openMaxMB.
        static std::unique_ptr<TextDocument> Open(const std::filesystem::path& path, TextDocumentServices services,
                                                  std::string& error);

        const std::string& Title() const override { return m_title; }
        Arcane::Guid AssetGuid() const override { return m_guid; }
        bool Dirty() const override;
        bool Save() override;
        bool WindowFocused() const override { return m_windowFocused; }
        void Draw(bool& requestClose) override;
        void NoteMoved(const std::filesystem::path& newPath) override;
        void NoteReopened() override;

        [[nodiscard]] std::filesystem::path CanonicalPath() const { return m_canonical; }
        [[nodiscard]] const std::filesystem::path& Path() const noexcept { return m_path; }
        [[nodiscard]] const std::string& WindowLabel() const noexcept { return m_windowLabel; }
        // The PRIMARY model and view (canonical accessors).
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
        // TE6 (spec s5.4): Open as Text on an asset with a dedicated editor opens locked.
        void SetReadOnlyLock(bool locked);

        // Rev-2 A10: called before the first buffer change of every path that changes the
        // buffer from outside a view's input step (Reopen with Encoding, the save
        // transforms, a reload, a Follow append, convert line endings). Runs the one
        // installed hook; empty-safe. TE5a-22 subscribes the vim adapter (an open Insert
        // transaction ends first, finding 5a.7); nothing in TE2-TE4 subscribes.
        void NotifyOutsideChange() { if (m_outsideChange) m_outsideChange(); }
        void SetOutsideChangeHook(std::function<void()> hook) { m_outsideChange = std::move(hook); }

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
        void DrawBanner();
        [[nodiscard]] std::string Name() const;
        [[nodiscard]] std::uint64_t MaxOpenBytes() const;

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
        Text::TextEncoding                m_encoding = Text::TextEncoding::Utf8;
        std::optional<Text::TextEncoding> m_forcedEncoding;   // the Reopen with Encoding choice
        TextReadOnlyReason                m_contentReadOnly = TextReadOnlyReason::None;
        TextReadOnlyReason                m_readOnlyReason = TextReadOnlyReason::None;
        bool                              m_locked = false;
        SyncedFileState                   m_synced;
        std::string                       m_heldRaw;          // the raw held tail bytes of the file as read (UTF-16 only)
        TextBanner                        m_banner;
        std::string                       m_note;
        bool                              m_windowFocused = false;
        std::function<void()>             m_outsideChange;    // rev-2 A10: empty until TE5a-22 subscribes
    };
}
