#include "TextEditor/Document/TextDocument.hpp"

#include "Input/EditorActions.hpp"
#include "TextEditor/TextSettings.hpp"

#include <Arcane/Config/Settings.hpp>
#include <Arcane/Core/Constant.hpp>

#include <Arcane/Text/Core/TextCommands.hpp>
#include <Arcane/Text/Core/Utf8.hpp>

#include <imgui.h>

#include <algorithm>
#include <cstdio>
#include <expected>
#include <optional>

namespace Arcane::Editor
{
    namespace
    {
        ARC_CONSTANT("units: bytes per MiB (editor.text.*MB settings)")
        constexpr std::uint64_t kBytesPerMiB = 1024ull * 1024ull;

        std::string Utf8(const std::filesystem::path& p)
        {
            const std::u8string u = p.u8string();
            return std::string(reinterpret_cast<const char*>(u.data()), u.size());
        }

        // The new decoding can leave an endpoint inside a code point: step it down to
        // the lead byte of the unit that holds it. Bounded like Utf8::PrevUnitStart: look
        // back at most 3 bytes and read at most 4 bytes around the endpoint from the rope.
        Text::ByteOffset SnapToCodePoint(const Text::Rope& rope, Text::ByteOffset at)
        {
            const Text::ByteOffset size = rope.Size();
            const Text::ByteOffset i = std::min<Text::ByteOffset>(at, size);
            std::string window;
            for (Text::ByteOffset len = 1; len <= 3 && len <= i; ++len)
            {
                const Text::ByteOffset from = i - len;
                rope.CopyTo(Text::ByteRange{ from, std::min<Text::ByteOffset>(from + 4, size) }, window);
                const Text::Utf8::Unit u = Text::Utf8::DecodeAt(window, 0);
                if (u.valid && u.length > len)
                    return from;
            }
            return i;
        }

        void SnapSelectionsToCodePoints(TextModel& model)
        {
            const Text::Rope& rope = model.buffer.Text();
            std::vector<Text::Selection> sels(model.selections.All().begin(), model.selections.All().end());
            for (Text::Selection& sel : sels)
            {
                sel.anchor = SnapToCodePoint(rope, sel.anchor);
                sel.head = SnapToCodePoint(rope, sel.head);
            }
            std::optional<Text::Selection> pending = model.selections.Pending();
            const std::size_t primary = model.selections.PrimaryIndex();
            Text::TextCommands cmds(model.buffer, model.selections, DefaultEditContext(model));
            cmds.SetSelections(std::move(sels), primary);
            if (pending)
                model.selections.SetPending(SnapToCodePoint(rope, pending->anchor), SnapToCodePoint(rope, pending->head));
        }

        // The codec's content verdict -> the document's read-only reason.
        TextReadOnlyReason FromContentReason(Text::ReadOnlyReason reason)
        {
            switch (reason)
            {
            case Text::ReadOnlyReason::None:         return TextReadOnlyReason::None;
            case Text::ReadOnlyReason::InvalidUtf8:  return TextReadOnlyReason::InvalidUtf8;
            case Text::ReadOnlyReason::InvalidUtf16: return TextReadOnlyReason::InvalidUtf16;
            case Text::ReadOnlyReason::Binary:       return TextReadOnlyReason::Binary;
            }
            return TextReadOnlyReason::Binary;   // unknown: the safe side
        }
    }

    Text::DecodedText DecodeHolding(std::string_view bytes, const Text::DecodeOptions& options)
    {
        Text::DecodedText decoded = Text::DecodeFile(bytes, options);
        const bool utf16 = decoded.encoding == Text::TextEncoding::Utf16LE || decoded.encoding == Text::TextEncoding::Utf16BE;
        if (!utf16)
            return decoded;
        const std::size_t keep = 2 + CompleteTailLength(bytes.substr(2), decoded.encoding);
        if (keep >= bytes.size())
            return decoded;
        Text::DecodedText prefix = Text::DecodeFile(bytes.substr(0, keep), options);
        prefix.heldBytes = bytes.size() - keep;
        return prefix;
    }

    std::vector<TextBannerAction> BannerActions(const TextBanner& b)
    {
        switch (b.kind)
        {
        case TextBannerKind::None:            return {};
        case TextBannerKind::ReadOnlyContent: return { TextBannerAction::ReopenAs1252 };
        case TextBannerKind::SaveFailed:      return { TextBannerAction::Retry, TextBannerAction::Dismiss };
        }
        return {};
    }

    const char* BannerActionLabel(TextBannerAction a)
    {
        switch (a)
        {
        case TextBannerAction::ReopenAs1252: return "Reopen as Windows-1252";
        case TextBannerAction::Retry:        return "Retry";
        case TextBannerAction::Dismiss:      return "Dismiss";
        }
        return "?";
    }

    const char* EncodingLabel(Text::TextEncoding e)
    {
        switch (e)
        {
        case Text::TextEncoding::Utf8:        return "UTF-8";
        case Text::TextEncoding::Utf8Bom:     return "UTF-8 with BOM";
        case Text::TextEncoding::Utf16LE:     return "UTF-16 LE";
        case Text::TextEncoding::Utf16BE:     return "UTF-16 BE";
        case Text::TextEncoding::Windows1252: return "Windows-1252";
        }
        return "?";
    }

    TextDocument::TextDocument(std::filesystem::path path, std::filesystem::path canonical, TextDocumentServices services)
        : m_path(std::move(path)), m_canonical(std::move(canonical)), m_services(std::move(services))
    {
        m_guid = m_services.peekGuid ? m_services.peekGuid(m_canonical) : Arcane::Guid::Nil();
        char id[24] = {};
        std::snprintf(id, sizeof(id), "%016llx", static_cast<unsigned long long>(HashBytes(Utf8(m_canonical))));
        m_labelId = std::string("###textdoc_") + id;
        Retitle();
    }

    std::unique_ptr<TextDocument> TextDocument::Open(const std::filesystem::path& path, TextDocumentServices services,
                                                     std::string& error)
    {
        const std::optional<std::filesystem::path> canonical = CanonicalFilePath(path);
        if (!canonical)
        {
            error = "'" + Utf8(path) + "' could not be opened: it is missing or not accessible";
            return nullptr;
        }
        std::unique_ptr<TextDocument> doc(new TextDocument(path, *canonical, std::move(services)));
        const ReadOutcome r = ReadFileShared(*canonical, doc->MaxOpenBytes());
        if (r.tooLarge)
        {
            error = "'" + doc->Name() + "' is " + std::to_string(r.stamp.size / kBytesPerMiB) + " MB, above editor.text.openMaxMB ("
                  + std::to_string(Arcane::Settings<TextSettings>().openMaxMB) + " MB) -- open it externally";
            return nullptr;
        }
        if (!r.ok)
        {
            error = "'" + doc->Name() + "' could not be read (Windows error " + std::to_string(r.win32Error) + ")";
            return nullptr;
        }
        const Text::DecodedText decoded = DecodeHolding(r.bytes, doc->CurrentDecodeOptions());
        doc->m_model = std::make_unique<TextModel>(Text::Rope::FromUtf8(decoded.text), decoded.eols);
        doc->m_model->buffer.MarkSaved();   // a freshly read document equals its file
        // editor.text.undoGroupMs / undoMemoryMB from the first keystroke (TE2-17 re-applies the
        // live values before every reload).
        doc->m_model->buffer.SetUndoPolicy(ToUndoPolicy(Arcane::Settings<TextSettings>()));
        doc->m_view = std::make_unique<TextEditorView>(*doc->m_model);
        doc->AdoptDecoded(r, decoded.encoding, decoded.readOnly, decoded.heldBytes);
        // The model, buffer and view above are created HERE only. AdoptDecoded is metadata
        // (encoding, read-only reason, synced stamp, banner): ReopenWithEncoding and TE2-17's
        // reload re-run it over the SAME buffer. Everything bound to the buffer or the view
        // (TE3-30's InitHighlight(), TE4's overlays and members) is built in InitAfterLoad,
        // once per document (D-R2).
        doc->InitAfterLoad();
        return doc;
    }

    std::function<void(TextModel*, TextEditorView*)>& TextDocument::InitAfterLoadProbeForTest()
    {
        static std::function<void(TextModel*, TextEditorView*)> probe;
        return probe;
    }

    void TextDocument::InitAfterLoad()
    {
        if (const auto& probe = InitAfterLoadProbeForTest())
            probe(m_model.get(), m_view.get());
        // D-R2: later tasks append the buffer- and view-bound construction here
        // (TE3-30 InitHighlight, TE4-11/14/15/17/18/22, TE6), in task order.
    }

    Text::DecodeOptions TextDocument::CurrentDecodeOptions() const
    {
        Text::DecodeOptions options = ToDecodeOptions(Arcane::Settings<TextSettings>());
        options.forced = m_forcedEncoding;
        return options;
    }

    std::uint64_t TextDocument::MaxOpenBytes() const
    {
        return static_cast<std::uint64_t>(std::max<std::uint32_t>(1u, Arcane::Settings<TextSettings>().openMaxMB)) * kBytesPerMiB;
    }

    std::string TextDocument::Name() const { return Utf8(m_path.filename()); }

    void TextDocument::Retitle()
    {
        m_title = Name();
        m_windowLabel = m_title + m_labelId;
        m_canonicalUtf8 = Utf8(m_canonical);
    }

    void TextDocument::RecomputeReadOnly()
    {
        m_readOnlyReason = m_locked ? TextReadOnlyReason::Locked : m_contentReadOnly;
    }

    void TextDocument::SetReadOnlyLock(bool locked)
    {
        m_locked = locked;
        RecomputeReadOnly();
    }

    void TextDocument::SyncFrom(std::string_view bytes, const FileStamp& stamp)
    {
        m_synced.stamp = stamp;
        m_synced.windowHash = HashBytes(bytes.substr(static_cast<std::size_t>(AppendWindowStart(bytes.size()))));
        m_synced.lastUnit = LastUnitOf(bytes, m_encoding);
    }

    void TextDocument::AdoptDecoded(const ReadOutcome& read, Text::TextEncoding encoding, Text::ReadOnlyReason readOnly,
                                    std::size_t heldBytes)
    {
        m_encoding = encoding;
        m_contentReadOnly = FromContentReason(readOnly);
        RecomputeReadOnly();
        // Rev-2 T1: a UTF-16 file with an odd byte count decodes up to its stray last
        // byte, which TE1-11 HOLDS (not in the text). The synced size and window end
        // before it, so the next poll reads it as the start of an appended tail and
        // CompleteTailLength completes the unit once its other half is written.
        const std::size_t held = std::min<std::size_t>(heldBytes, read.bytes.size());
        m_heldRaw = read.bytes.substr(read.bytes.size() - held);   // written back after the body on save
        FileStamp stamp = read.stamp;
        stamp.size -= held;
        SyncFrom(std::string_view(read.bytes).substr(0, read.bytes.size() - held), stamp);
        const char* what = nullptr;
        switch (m_contentReadOnly)
        {
        case TextReadOnlyReason::Binary:       what = "contains NUL bytes"; break;
        case TextReadOnlyReason::InvalidUtf8:  what = "is not valid UTF-8"; break;
        case TextReadOnlyReason::InvalidUtf16: what = "is not valid UTF-16"; break;
        case TextReadOnlyReason::None:
        case TextReadOnlyReason::Locked:       break;
        }
        if (what == nullptr)
            m_banner = {};
        else
            m_banner = TextBanner{ TextBannerKind::ReadOnlyContent,
                "'" + Name() + "' " + what + ", so it opened read-only and keeps its bytes exactly. "
                "If it is a legacy text file, reopen it as Windows-1252." };
    }

    bool TextDocument::Dirty() const { return m_model->buffer.Dirty(); }

    bool TextDocument::ReopenWithEncoding(Text::TextEncoding encoding)
    {
        if (Dirty())
            return false;
        const ReadOutcome r = ReadFileShared(m_canonical, MaxOpenBytes());
        if (r.tooLarge)
        {
            ShowNote("Could not reread '" + Name() + "': it is now " + std::to_string(r.stamp.size / kBytesPerMiB)
                     + " MB, above editor.text.openMaxMB (" + std::to_string(Arcane::Settings<TextSettings>().openMaxMB) + " MB)");
            return false;
        }
        if (!r.ok)
        {
            ShowNote("Could not reread '" + Name() + "' (Windows error " + std::to_string(r.win32Error) + ")");
            return false;
        }
        m_forcedEncoding = encoding;
        Text::DecodedText decoded = DecodeHolding(r.bytes, CurrentDecodeOptions());
        const Text::TextEncoding decodedAs = decoded.encoding;
        const Text::ReadOnlyReason contentReadOnly = decoded.readOnly;
        const std::size_t heldBytes = decoded.heldBytes;

        NotifyOutsideChange();   // rev-2 A10: before the buffer changes (vim ends an open Insert transaction)
        // The SAME buffer (the view, a split view and every observer stay bound):
        // no new model, no Rebind.
        Text::TextBuffer& buffer = m_model->buffer;
        buffer.ReloadExternal(std::move(decoded.text), std::move(decoded.eols), m_model->selections);
        buffer.ClearHistory();   // spec s3.5 / CANON D5: undo must not reach text decoded under the old encoding
        buffer.MarkSaved();      // the buffer equals the file again
        m_model->selections.ClampTo(buffer.Text().Size());
        SnapSelectionsToCodePoints(*m_model);

        AdoptDecoded(r, decodedAs, contentReadOnly, heldBytes);
        ShowNote(std::string("Reopened '") + Name() + "' as " + EncodingLabel(m_encoding)
                 + ". Undo history was cleared: the earlier text was decoded as a different encoding.");
        return true;
    }

    bool TextDocument::Save()
    {
        if (ReadOnly())
            return false;
        Text::TextBuffer& buffer = m_model->buffer;
        const std::expected<std::string, Text::EncodeError> encoded = Text::EncodeFile(buffer.Text(), buffer.Eols(), m_encoding);
        if (!encoded)
        {
            m_banner = TextBanner{ TextBannerKind::SaveFailed, "Could not save '" + Name() + "': " + encoded.error().message
                                   + ". Your changes are still here." };
            return false;
        }
        // Held UTF-16 tail bytes (a lone high surrogate, a stray byte) belong to the file
        // but not to the text: they are written back unchanged after the encoded body.
        const std::string bytes = *encoded + m_heldRaw;
        SaveRequest req;
        req.target = m_canonical;
        req.bytes = bytes;
        const SaveOutcome out = SaveFileBytes(req);
        if (!SavedOk(out.status))
        {
            m_banner = TextBanner{ TextBannerKind::SaveFailed, "Could not save '" + Name() + "' (Windows error "
                                   + std::to_string(out.win32Error) + "). Your changes are still here." };
            return false;
        }
        buffer.MarkSaved();
        m_synced.selfSave = out.written;
        // Finding 2.15: the synced stamp is what WE wrote (our size, the save's own
        // mtime), never a fresh stat -- an append landing between the replace and a
        // stat would otherwise be absorbed into the stamp and never shown.
        SyncFrom(std::string_view(bytes).substr(0, bytes.size() - m_heldRaw.size()),
                 FileStamp{ true, out.written.size - m_heldRaw.size(), out.written.mtime, 0 });
        m_banner = {};
        return true;
    }

    void TextDocument::ApplyBannerAction(TextBannerAction a)
    {
        switch (a)
        {
        case TextBannerAction::ReopenAs1252: (void)ReopenWithEncoding(Text::TextEncoding::Windows1252); break;
        case TextBannerAction::Retry:        (void)Save(); break;
        case TextBannerAction::Dismiss:      m_banner = {}; break;
        }
    }

    void TextDocument::NoteMoved(const std::filesystem::path& newPath)
    {
        m_path = newPath;
        m_canonical = CanonicalFilePath(newPath).value_or(newPath);
        Retitle();
    }

    void TextDocument::NoteReopened()
    {
        m_view->Focus();
    }

    void TextDocument::DrawBanner()
    {
        if (m_banner.kind != TextBannerKind::None)
        {
            ImGui::PushTextWrapPos(0.0f);
            ImGui::TextUnformatted(m_banner.message.c_str());
            ImGui::PopTextWrapPos();
            std::optional<TextBannerAction> clicked;
            for (const TextBannerAction a : BannerActions(m_banner))
            {
                ImGui::PushID(static_cast<int>(a));
                if (ImGui::SmallButton(BannerActionLabel(a)))
                    clicked = a;
                ImGui::PopID();
                ImGui::SameLine();
            }
            ImGui::NewLine();
            ImGui::Separator();
            if (clicked)
                ApplyBannerAction(*clicked);
        }
        if (!m_note.empty())
        {
            ImGui::TextDisabled("%s", m_note.c_str());
            ImGui::SameLine();
            if (ImGui::SmallButton("Dismiss##textnote"))
                ShowNote("");
        }
    }

    void TextDocument::Draw(bool& requestClose)
    {
        bool open = true;
        const bool visible = ImGui::Begin(m_windowLabel.c_str(), &open, Dirty() ? ImGuiWindowFlags_UnsavedDocument : 0);
        ImGui::SetItemTooltip("%s", m_canonicalUtf8.c_str());   // the tab (or title bar) is LastItemData after Begin
        if (!visible)
        {
            m_windowFocused = false;
            ImGui::End();
            requestClose = !open;
            return;
        }
        m_windowFocused = ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows);
        EditorActions& keys = EditorActions::Get();
        if (m_windowFocused)
        {
            keys.MarkContextActive(ActionContext::Document);
            if (keys.Pressed("document.save"))
                (void)RequestSave();
        }
        DrawBanner();
        m_view->Draw("##text", ImVec2(0.0f, 0.0f), ReadOnly());
        ImGui::End();
        requestClose = !open;
    }
}
