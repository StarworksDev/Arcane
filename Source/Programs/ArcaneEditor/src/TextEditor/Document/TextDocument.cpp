#include "TextEditor/Document/TextDocument.hpp"

#include "Input/EditorActions.hpp"
#include "TextEditor/TextSettings.hpp"

#include <Arcane/Config/Settings.hpp>
#include <Arcane/Core/Constant.hpp>

#include <Arcane/Text/Core/TextCommands.hpp>
#include <Arcane/Text/Core/Utf8.hpp>

#include <imgui.h>

#include <algorithm>
#include <chrono>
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
        using A = TextBannerAction;
        switch (b.kind)
        {
        case TextBannerKind::None:             return {};
        case TextBannerKind::ReadOnlyContent:  return { A::ReopenAs1252 };
        case TextBannerKind::SaveFailed:       return { A::Retry, A::SaveAs, A::Dismiss };
        case TextBannerKind::SaveReadOnly:
            return b.confirmingRemoveReadOnly ? std::vector<A>{ A::ConfirmRemoveReadOnly, A::Cancel }
                                              : std::vector<A>{ A::SaveAs, A::RemoveReadOnlyAndSave, A::Cancel };
        case TextBannerKind::SaveAccessDenied: return { A::SaveAs, A::Cancel };
        case TextBannerKind::SaveInUse:
            return b.overwriteInPlaceAvailable ? std::vector<A>{ A::Retry, A::SaveAs, A::OverwriteInPlace, A::Cancel }
                                               : std::vector<A>{ A::Retry, A::SaveAs, A::Cancel };
        case TextBannerKind::SaveHolders:
            return b.overwriteInPlaceAvailable ? std::vector<A>{ A::OverwriteInPlace, A::SaveAnyway, A::Cancel }
                                               : std::vector<A>{ A::SaveAnyway, A::Cancel };
        case TextBannerKind::SaveRecovery:     return { A::Retry, A::SaveAs, A::Dismiss };
        case TextBannerKind::SaveEncodeError:  return { A::SaveAsUtf8, A::SaveAs, A::Dismiss };
        }
        return {};
    }

    const char* BannerActionLabel(TextBannerAction a)
    {
        switch (a)
        {
        case TextBannerAction::ReopenAs1252:          return "Reopen as Windows-1252";
        case TextBannerAction::Retry:                 return "Retry";
        case TextBannerAction::Dismiss:               return "Dismiss";
        case TextBannerAction::SaveAs:                return "Save As...";
        case TextBannerAction::RemoveReadOnlyAndSave: return "Remove read-only and save";
        case TextBannerAction::ConfirmRemoveReadOnly: return "Yes, remove read-only and save";
        case TextBannerAction::OverwriteInPlace:      return "Overwrite in place (not atomic)";
        case TextBannerAction::SaveAnyway:            return "Save anyway";
        case TextBannerAction::Cancel:                return "Cancel";
        case TextBannerAction::SaveAsUtf8:            return "Save as UTF-8";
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

    double TextDocument::Now() const
    {
        if (m_services.now)
            return m_services.now();
        return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
    }

    void TextDocument::NoteExternalWrite() { m_lastExternalWrite = Now(); }

    bool TextDocument::RecentExternalWrite() const
    {
        return m_lastExternalWrite
            && Now() - *m_lastExternalWrite < static_cast<double>(Arcane::Settings<TextSettings>().recentWriteSeconds);
    }

    std::string TextDocument::ReadOnlyReasonText() const
    {
        const std::filesystem::path& about = m_pendingSaveAs ? m_pendingSaveAs->target : m_canonical;
        return m_services.readOnlyReason ? m_services.readOnlyReason(about) : std::string("it may be under version control");
    }

    std::string TextDocument::HoldersMessage(const std::string& name, const std::vector<FileHolder>& holders) const
    {
        if (!holders.empty())
        {
            std::string who;
            for (std::size_t i = 0; i < holders.size(); ++i)
            {
                if (i > 0) who += i + 1 == holders.size() ? " and " : ", ";
                who += (holders[i].thisProcess ? std::string("this editor") : holders[i].appName)
                     + " (pid " + std::to_string(holders[i].pid) + ")";
            }
            return "'" + name + "' is open in " + who + ". Replacing it would detach a program that is still writing it.";
        }
        if (m_follow)
            return "'" + name + "' is being followed. Replacing it would detach the program writing it.";
        return "'" + name + "' was written by another program in the last "
             + std::to_string(Arcane::Settings<TextSettings>().recentWriteSeconds)
             + " seconds. Replacing it could detach a program that is still writing it.";
    }

    std::expected<std::string, Text::EncodeError> TextDocument::EncodeForSave(Text::TextEncoding encoding)
    {
        const TextSettings& s = Arcane::Settings<TextSettings>();
        Text::TextCommands cmds(m_model->buffer, m_model->selections, DefaultEditContext(*m_model));
        if (s.trimTrailingWhitespace)
            (void)cmds.TrimTrailingWhitespace();
        if (s.ensureFinalNewline)
            (void)cmds.EnsureFinalNewline();
        return Text::EncodeFile(m_model->buffer.Text(), m_model->buffer.Eols(), encoding);
    }

    std::string TextDocument::EncodeErrorMessage(const Text::EncodeError& e, Text::TextEncoding encoding) const
    {
        char codePoint[16] = {};
        std::snprintf(codePoint, sizeof(codePoint), "U+%04X", static_cast<unsigned>(e.value));
        return std::string("Cannot save as ") + EncodingLabel(encoding) + ": line " + std::to_string(e.row + 1u)
             + ", byte " + std::to_string(e.byteCol + 1u) + " holds " + codePoint
             + " it cannot represent. Nothing was written; Save as UTF-8 keeps every character.";
    }

    void TextDocument::AdoptSavedEncoding(Text::TextEncoding encoding, const std::filesystem::path& target)
    {
        if (encoding == m_encoding)
            return;
        const char* was = EncodingLabel(m_encoding);
        m_encoding = encoding;
        m_forcedEncoding.reset();   // the file is no longer what Reopen with Encoding chose: let a reload detect it
        m_heldRaw.clear();          // the held tail was bytes of the OLD encoding; this save did not write it
        ShowNote(std::string("Saved '") + Utf8(target.filename()) + "' as " + EncodingLabel(encoding) + " (it was " + was + ").");
    }

    bool TextDocument::Save()
    {
        m_pendingSaveAs.reset();   // a new save of the original supersedes a failed Save As
        return SaveWith(SaveMode::Atomic);
    }

    SaveGestureResult TextDocument::RequestSave()
    {
        m_pendingSaveAs.reset();
        if (SaveWith(SaveMode::Atomic))
            return SaveGestureResult::Saved;
        return m_banner.kind == TextBannerKind::SaveHolders ? SaveGestureResult::Deferred : SaveGestureResult::Refused;
    }

    bool TextDocument::SaveWith(SaveMode mode, std::optional<Text::TextEncoding> as)
    {
        if (ReadOnly())
            return false;   // read-only content never saves (spec s3.5)
        NotifyOutsideChange();   // rev-2 A10: the trim / final-newline transforms may edit the buffer
        const Text::TextEncoding encoding = as.value_or(m_encoding);
        const std::expected<std::string, Text::EncodeError> encoded = EncodeForSave(encoding);
        if (!encoded)
        {
            m_banner = TextBanner{ TextBannerKind::SaveEncodeError, EncodeErrorMessage(encoded.error(), encoding) };
            return false;   // nothing written; the buffer stays dirty
        }
        // Held UTF-16 tail bytes (a lone high surrogate, a stray byte) belong to the file
        // but not to the text: written back unchanged after the encoded body on every
        // save path, unless this save changes the encoding (they are the old one's bytes).
        const std::string noHeld;
        const std::string& held = (encoding == m_encoding) ? m_heldRaw : noHeld;
        const std::string bytes = *encoded + held;
        SaveRequest req;
        req.target = m_canonical;   // the canonical path, never the as-opened spelling
        req.bytes = bytes;
        req.mode = mode;
        req.underFollow = m_follow;
        req.recentExternalWrite = RecentExternalWrite();
        const SaveOutcome out = SaveFileBytes(req, m_services.saveOps ? *m_services.saveOps : RealSaveFileOps());
        const bool ok = HandleSaveOutcome(out, bytes, held.size(), encoding, m_canonical);
        if (ok && m_services.afterSave)
            m_services.afterSave(*this);
        return ok;
    }

    bool TextDocument::SaveAs(const std::filesystem::path& target, std::optional<Text::TextEncoding> as)
    {
        return SaveAsWith(target, SaveMode::Atomic, as);
    }

    bool TextDocument::SaveAsWith(const std::filesystem::path& target, SaveMode mode, std::optional<Text::TextEncoding> as)
    {
        if (ReadOnly())
            return false;
        // Finding 2.16: one tab per file (spec s5.3) -- a Save As onto a file another
        // document holds would give two live documents for it. Refused before writing.
        const std::filesystem::path targetKey = CanonicalFilePath(target).value_or(target);
        if (targetKey != m_canonical && m_services.saveAsTargetOpenElsewhere
            && m_services.saveAsTargetOpenElsewhere(*this, targetKey))
        {
            ShowNote("'" + Utf8(target.filename()) + "' is already open in another tab -- save or close it there first. "
                     "Nothing was written.");
            return false;
        }
        NotifyOutsideChange();   // rev-2 A10: the trim / final-newline transforms may edit the buffer
        // Any banner this attempt raises belongs to THIS target: its buttons save here.
        m_pendingSaveAs = PendingSaveAs{ targetKey, as };
        const Text::TextEncoding encoding = as.value_or(m_encoding);
        const std::expected<std::string, Text::EncodeError> encoded = EncodeForSave(encoding);
        if (!encoded)
        {
            m_banner = TextBanner{ TextBannerKind::SaveEncodeError, EncodeErrorMessage(encoded.error(), encoding) };
            return false;
        }
        const std::string noHeld;
        const std::string& held = (encoding == m_encoding) ? m_heldRaw : noHeld;
        const std::string bytes = *encoded + held;
        SaveRequest req;
        req.target = targetKey;   // canonical, like the open-elsewhere check (carry b)
        req.bytes = bytes;
        req.mode = mode;
        const SaveOutcome out = SaveFileBytes(req, m_services.saveOps ? *m_services.saveOps : RealSaveFileOps());
        if (!SavedOk(out.status))
            return HandleSaveOutcome(out, bytes, held.size(), encoding, targetKey);
        m_pendingSaveAs.reset();
        m_path = target;
        m_canonical = CanonicalFilePath(target).value_or(target);
        m_guid = m_services.peekGuid ? m_services.peekGuid(m_canonical) : Arcane::Guid::Nil();
        m_lastExternalWrite.reset();   // both belong to the file we left
        m_aclNoteShown = false;
        Retitle();
        const bool ok = HandleSaveOutcome(out, bytes, held.size(), encoding, targetKey);
        if (m_services.identityChanged)
            m_services.identityChanged(*this);
        if (ok && m_services.afterSave)
            m_services.afterSave(*this);   // after the re-key: it sees the new identity
        return ok;
    }

    bool TextDocument::HandleSaveOutcome(const SaveOutcome& out, const std::string& bytes, std::size_t heldLen,
                                         Text::TextEncoding encoding, const std::filesystem::path& target)
    {
        const std::string name = Utf8(target.filename());
        const std::string err = std::to_string(out.win32Error);
        switch (out.status)
        {
        case SaveStatus::Saved:
        case SaveStatus::SavedWithoutAclPreservation:
            m_model->buffer.MarkSaved();
            m_model->buffer.BreakUndoGroup();   // a save ends the typing group (spec s3.3)
            m_synced.selfSave = out.written;
            AdoptSavedEncoding(encoding, target);   // before the sync: LastUnitOf reads m_encoding
            // Finding 2.15: the stamp is what WE wrote (our size, the save's own mtime);
            // a fresh stat here would absorb an append that landed after the replace.
            // It stops short of the held tail: size and window hash cover the body only.
            SyncFrom(std::string_view(bytes).substr(0, bytes.size() - heldLen),
                     FileStamp{ true, out.written.size - heldLen, out.written.mtime, 0 });
            m_banner = {};
            if (out.status == SaveStatus::SavedWithoutAclPreservation && !m_aclNoteShown)
            {
                ShowNote("Saved '" + name + "' without keeping its permissions: this volume does not support ReplaceFileW.");
                m_aclNoteShown = true;
            }
            return true;
        case SaveStatus::ReadOnlyAttribute:
            m_banner = TextBanner{ TextBannerKind::SaveReadOnly, "'" + name + "' is read-only -- " + ReadOnlyReasonText()
                + ". Removing the flag behind a version control system's back is how work gets lost; Save As keeps your changes elsewhere." };
            break;
        case SaveStatus::AccessDenied:
            m_banner = TextBanner{ TextBannerKind::SaveAccessDenied, "Windows denied writing '" + name + "' -- "
                + ReadOnlyReasonText() + ". Save As keeps your changes elsewhere." };
            break;
        case SaveStatus::SharingViolation:
            m_banner = TextBanner{ TextBannerKind::SaveInUse, "'" + name + "' is in use by another program. Nothing was written.",
                                   out.overwriteInPlaceAvailable };
            break;
        case SaveStatus::HoldersPresent:
            m_banner = TextBanner{ TextBannerKind::SaveHolders, HoldersMessage(name, out.holders), out.overwriteInPlaceAvailable };
            break;
        case SaveStatus::RecoveredOriginalIntact:
            m_banner = TextBanner{ TextBannerKind::SaveRecovery, "Saving '" + name + "' failed (Windows error " + err
                + "); the file on disk is unchanged. Your changes are still here." };
            break;
        case SaveStatus::RecoveredFromBackup:
            m_banner = TextBanner{ TextBannerKind::SaveRecovery, "Saving '" + name + "' failed part-way (Windows error " + err
                + "); the original was put back. Your changes are still here." };
            break;
        case SaveStatus::RecoveryFailed:
            m_banner = TextBanner{ TextBannerKind::SaveRecovery, "Saving '" + name + "' failed part-way and the original could not "
                "be put back. Nothing is lost: the original is '" + Utf8(out.backupPath) + "' and your version is '"
                + Utf8(out.tempPath) + "'." };
            break;
        case SaveStatus::WriteFailed:
            m_banner = TextBanner{ TextBannerKind::SaveFailed, "Could not save '" + name + "' (Windows error " + err
                + "). Your changes are still here." };
            break;
        }
        return false;
    }

    void TextDocument::SaveByRoute(SaveMode mode, std::optional<Text::TextEncoding> as)
    {
        if (m_pendingSaveAs)
        {
            const PendingSaveAs pending = *m_pendingSaveAs;   // SaveAsWith overwrites it
            (void)SaveAsWith(pending.target, mode, as ? as : pending.as);
        }
        else
            (void)SaveWith(mode, as);
    }

    void TextDocument::ApplyBannerAction(TextBannerAction a)
    {
        switch (a)
        {
        case TextBannerAction::ReopenAs1252:
            (void)ReopenWithEncoding(Text::TextEncoding::Windows1252);
            break;
        case TextBannerAction::Retry:
            SaveByRoute(SaveMode::Atomic, std::nullopt);
            break;
        case TextBannerAction::SaveAs:
            if (m_services.requestSaveAsPath)
                m_services.requestSaveAsPath(*this);
            break;
        case TextBannerAction::RemoveReadOnlyAndSave:
            // The confirmation repeats the readOnlyReason phrase verbatim (TE6-22's tests rely on it).
            m_banner.confirmingRemoveReadOnly = true;
            m_banner.message = "Remove the read-only flag from '" + (m_pendingSaveAs ? Utf8(m_pendingSaveAs->target.filename()) : Name()) + "' and save? " + ReadOnlyReasonText()
                             + " -- if a version control system locked it, your change may be lost or conflict.";
            break;
        case TextBannerAction::ConfirmRemoveReadOnly:
            SaveByRoute(SaveMode::RemoveReadOnlyThenAtomic, std::nullopt);
            break;
        case TextBannerAction::OverwriteInPlace:
            SaveByRoute(SaveMode::OverwriteInPlace, std::nullopt);
            break;
        case TextBannerAction::SaveAnyway:
            SaveByRoute(SaveMode::AtomicSkipHolderCheck, std::nullopt);
            break;
        case TextBannerAction::SaveAsUtf8:
            if (m_banner.kind == TextBannerKind::SaveEncodeError)
                SaveByRoute(SaveMode::Atomic, Text::TextEncoding::Utf8);   // finding 2.12
            break;
        case TextBannerAction::Cancel:
        case TextBannerAction::Dismiss:
            m_pendingSaveAs.reset();
            m_banner = {};
            break;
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
