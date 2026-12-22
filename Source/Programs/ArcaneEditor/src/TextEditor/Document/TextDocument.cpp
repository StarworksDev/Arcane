#include "TextEditor/Document/TextDocument.hpp"

#include <Arcane/Text/Syntax/FoldMarkers.hpp>

#include "Input/EditorActions.hpp"
#include "TextEditor/TextSearchLimits.hpp"
#include "TextEditor/TextSettings.hpp"
#include "TextEditor/View/TextInputHook.hpp"
#include "TextEditor/View/TextSyntaxService.hpp"

#include <Arcane/Config/Settings.hpp>
#include <Arcane/Core/Constant.hpp>

#include <Arcane/Text/Core/FoldActions.hpp>
#include <Arcane/Text/Core/TextCommands.hpp>
#include <Arcane/Text/Core/Utf8.hpp>
#include <Arcane/Text/Syntax/Grammar.hpp>

#include <imgui.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <expected>
#include <format>
#include <optional>
#include <string>
#include <utility>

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
        case TextBannerKind::ChangedOnDisk:    return { A::Reload, A::KeepMine };
        case TextBannerKind::DeletedOnDisk:    return { A::Dismiss };
        case TextBannerKind::Locked:           return { A::EnableEditing };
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
        case TextBannerAction::Reload:                return "Reload";
        case TextBannerAction::KeepMine:              return "Keep mine";
        case TextBannerAction::EnableEditing:         return "Enable editing";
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
        InitHighlight();
        // TE4-24: typing and the baseline keys get the same context as the text.* rows.
        m_view->SetEditContextProvider([this](TextModel& m) { return MakeEditContext(m); });
        View().AddOverlay(&m_areaOverlay);   // TE4-9
        m_find = std::make_unique<FindBarModel>(Buffer());   // TE4-11
        m_find->SetReadOnly(ReadOnly());
        m_find->SetRevealHandler([this](Text::ByteRange r)    // TE4-24: a find landing opens the fold hiding it, then scrolls to it
        {
            TextModel& m = Model();
            const Text::Rope& rope = Buffer().Text();
            const bool unfolded = Text::FoldCommands::RevealSelections(m.folds, m.display, m.selections, rope);
            TextEditorView& v = View();
            const std::uint32_t row = m.display.BufferRowToDisplay(rope.OffsetToPoint(r.begin).row);
            const bool onScreen = !unfolded && v.VisibleRowCount() > 0
                               && row >= v.FirstVisibleDisplayRow() && row <= v.LastVisibleDisplayRow();
            v.RevealOffset(r.begin, !onScreen);               // centred when it was off screen; else only brought into view
        });
        View().AddOverlay(&m_searchOverlay);                 // TE4-11
        m_foldOverlay = std::make_unique<FoldGutterOverlay>(Model(), [] { return static_cast<std::uint32_t>(Arcane::Settings<TextSettings>().tabSize); });   // TE4-12
        View().AddOverlay(m_foldOverlay.get());                                                                                                          // TE4-12
    }

    FindBarFrame TextDocument::MakeFindFrame()
    {
        const TextSettings& s = Arcane::Settings<TextSettings>();
        TextEditorView& view = View();
        FindBarFrame f;
        f.selections = &view.Selections();
        const Text::GrammarSnapshot grammar = Grammar();
        f.wordChars = grammar ? std::string_view(grammar->Rules().Desc().wordChars) : std::string_view{};
        f.limits = SearchLimitsFromSettings(s);
        f.firstVisibleRow = view.Display().DisplayRowToBuffer(view.FirstVisibleDisplayRow());
        f.lastVisibleRow = view.Display().DisplayRowToBuffer(view.LastVisibleDisplayRow());
        f.scrollbarBuckets = static_cast<std::uint32_t>(std::max(1.0f, view.LineHeight() * static_cast<float>(
                                 view.LastVisibleDisplayRow() - view.FirstVisibleDisplayRow() + 1)));
        f.maxCursors = s.maxCursors;
        return f;
    }

    // ---- syntax highlighting (TE3-30) ----------------------------------------

    void TextDocument::InitHighlight()
    {
        if (!m_services.syntax)
            return;   // no highlighting (CANON A6)
        TextSyntaxService& syntax = *m_services.syntax;
        m_highlightText = std::make_unique<Arcane::Text::BufferHighlightText>(Buffer());
        m_highlight = syntax.CreateCache(*m_highlightText, syntax.DetectFor(CanonicalPath(), FirstLineForDetection()));
        m_grammarGeneration = syntax.Registry().Generation();
        View().SetRowColorRuns([this](std::uint32_t row, std::vector<ViewColorRun>& out) { return SyntaxRowColors(row, out); });
    }

    bool TextDocument::SyntaxRowColors(std::uint32_t row, std::vector<ViewColorRun>& out)
    {
        if (!m_highlight || !m_services.syntax)
            return false;
        // The view applies input INSIDE Draw, after this frame's BeginFrame/Sync:
        // re-sync once for an edit made since, so rows never mix old tokens with new bytes.
        if (m_highlight->SyncedVersion() != Buffer().Version())
            UpdateHighlightForViews();
        const Arcane::Text::LineTokens* tokens = m_highlight->Line(row);   // nullptr: not ready, the row draws plain (s4.4)
        if (!tokens)
            return false;
        const Arcane::Text::Rope& text = Buffer().Text();
        const auto lineBytes = static_cast<std::uint32_t>(text.LineEnd(row) - text.LineStart(row));
        Arcane::Text::StyleLine(lineBytes, tokens, m_services.syntax->Styles(), m_spans);
        // A ViewColorRun lasts until the next run, so a default-styled span carries the text colour explicitly.
        const ImU32 plain = ImGui::GetColorU32(ImGuiCol_Text);
        for (const Arcane::Text::StyledSpan& s : m_spans)
            out.push_back({ s.begin, s.style.hasColor ? static_cast<ImU32>(s.style.color) : plain });
        return true;   // bold/italic are carried in ScopeStyle but draw in the regular face (only JetBrains Mono Regular ships)
    }

    std::string TextDocument::FirstLineForDetection()
    {
        std::string line;
        Arcane::Text::CopyRowForTokenize(Buffer().Text(), 0, m_services.syntax->Limits().longLineMaxBytes, line);
        return line;
    }

    void TextDocument::SetLanguage(std::string_view grammarName)
    {
        if (!m_highlight || !m_services.syntax)
            return;
        if (Arcane::Text::GrammarSnapshot g = m_services.syntax->Registry().Find(grammarName))
            m_highlight->SetGrammar(std::move(g));
    }

    void TextDocument::UpdateHighlight(std::uint32_t firstVisibleRow, std::uint32_t lastVisibleRow)
    {
        if (!m_highlight || !m_services.syntax)
            return;
        TextSyntaxService& syntax = *m_services.syntax;
        if (syntax.Registry().Generation() != m_grammarGeneration)   // a grammar was reloaded (spec s4.1)
        {
            m_grammarGeneration = syntax.Registry().Generation();
            const Arcane::Text::GrammarSnapshot& current = m_highlight->Grammar();
            Arcane::Text::GrammarSnapshot next = current ? syntax.Registry().Find(current->Name()) : nullptr;
            if (!next)
                next = syntax.DetectFor(CanonicalPath(), FirstLineForDetection());
            m_highlight->SetGrammar(std::move(next));   // a no-op when the snapshot is unchanged
        }
        m_highlight->SetLimits(syntax.Limits());
        m_highlight->BeginFrame(firstVisibleRow, std::max(firstVisibleRow, lastVisibleRow));
    }

    void TextDocument::UpdateHighlightForViews()
    {
        // The primary view's visible buffer rows, from its last frame's facts (the scroll a frame
        // behind costs nothing: Line() still serves any visible row within syncCatchUpLines).
        // TE4-17 extends this to min(first) / max(last) over both views when split.
        const TextViewFacts& f = View().Facts();
        Model().SyncDisplay();
        const Arcane::Text::DisplayMap& d = Model().display;
        const std::uint32_t firstDisplay = d.BufferRowToDisplay(f.firstVisibleRow);
        const std::uint32_t lastDisplay =
            std::min(firstDisplay + std::max<std::uint32_t>(f.visibleRows, 1u) - 1u, std::max<std::uint32_t>(d.DisplayRowCount(), 1u) - 1u);
        UpdateHighlight(f.firstVisibleRow, d.DisplayRowToBuffer(lastDisplay));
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
        if (m_find) m_find->SetReadOnly(ReadOnly());
    }

    TextBanner TextDocument::LockBanner() const
    {
        return TextBanner{ TextBannerKind::Locked, "'" + Name() + "' has its own editor. This view is read-only." };
    }

    void TextDocument::SetReadOnlyLock(bool locked)
    {
        m_locked = locked;
        RecomputeReadOnly();
        if (locked)
        {
            // A save, disk or content banner already up keeps the strip: it
            // needs its own answer first. ApplyBannerAction hands the strip
            // back to the lock once that banner is gone.
            if (m_banner.kind == TextBannerKind::None)
                m_banner = LockBanner();
        }
        else if (m_banner.kind == TextBannerKind::Locked)
        {
            m_banner = {};
        }
    }

    bool TextDocument::EnableEditing()
    {
        ApplyBannerAction(TextBannerAction::EnableEditing);
        return !LockedByDedicatedEditor();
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
        m_pendingSaveAs.reset();   // the banner is replaced: no button may act on a failed Save As's target
        if (what == nullptr)
            m_banner = m_locked ? LockBanner() : TextBanner{};   // TE6-12: a reload under the lock keeps its banner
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
        TakeInUnseenChange();   // D-R10: a clean buffer never writes old text over a writer's lines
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
        const std::filesystem::path targetKey = CanonicalFilePath(target).value_or(target);
        // A Save As onto the document's OWN file is a save of it: the clean-buffer guard,
        // Follow and the recent-write holder check apply exactly as in SaveWith.
        const bool ownFile = targetKey == m_canonical;
        if (ownFile)
            TakeInUnseenChange();
        if (ReadOnly())
            return false;
        // Finding 2.16: one tab per file (spec s5.3) -- a Save As onto a file another
        // document holds would give two live documents for it. Refused before writing.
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
        // The held tail belongs to the OWN file (bytes its writer may still complete): a
        // Save As to another file never copies it (TE2-17 fix round 1, I1).
        const std::string noHeld;
        const std::string& held = (ownFile && encoding == m_encoding) ? m_heldRaw : noHeld;
        const std::string bytes = *encoded + held;
        SaveRequest req;
        req.target = targetKey;   // canonical, like the open-elsewhere check (carry b)
        req.bytes = bytes;
        req.mode = mode;
        req.underFollow = ownFile && m_follow;
        req.recentExternalWrite = ownFile && RecentExternalWrite();
        const SaveOutcome out = SaveFileBytes(req, m_services.saveOps ? *m_services.saveOps : RealSaveFileOps());
        if (!SavedOk(out.status))
            return HandleSaveOutcome(out, bytes, held.size(), encoding, targetKey);
        m_pendingSaveAs.reset();
        m_path = target;
        m_canonical = CanonicalFilePath(target).value_or(target);
        m_guid = m_services.peekGuid ? m_services.peekGuid(m_canonical) : Arcane::Guid::Nil();
        if (!ownFile)
        {
            m_lastExternalWrite.reset();   // both belong to the file we left (onto its own file, nothing was left)
            m_aclNoteShown = false;
            m_heldRaw.clear();             // the new file holds no partial character
            ResetSettleState();            // nor any pending replacement or banner stamp of the old one
        }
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
            m_pendingStamp.reset();   // the file is what we just wrote: nothing pending,
            m_bannerAck.reset();      // and no banner stands for an older disk state (D-R10)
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
        // The save buttons act only while a save banner is up, so a stray action (a
        // stale click, a test) never writes.
        case TextBannerAction::Retry:
        case TextBannerAction::ConfirmRemoveReadOnly:
        case TextBannerAction::OverwriteInPlace:
        case TextBannerAction::SaveAnyway:
        {
            const bool saveBanner = m_banner.kind == TextBannerKind::SaveFailed || m_banner.kind == TextBannerKind::SaveReadOnly
                                 || m_banner.kind == TextBannerKind::SaveInUse || m_banner.kind == TextBannerKind::SaveHolders
                                 || m_banner.kind == TextBannerKind::SaveRecovery;
            if (!saveBanner)
                break;
            const SaveMode mode = a == TextBannerAction::ConfirmRemoveReadOnly ? SaveMode::RemoveReadOnlyThenAtomic
                                : a == TextBannerAction::OverwriteInPlace      ? SaveMode::OverwriteInPlace
                                : a == TextBannerAction::SaveAnyway            ? SaveMode::AtomicSkipHolderCheck
                                                                               : SaveMode::Atomic;
            SaveByRoute(mode, std::nullopt);
            break;
        }
        case TextBannerAction::SaveAsUtf8:
            if (m_banner.kind == TextBannerKind::SaveEncodeError)
                SaveByRoute(SaveMode::Atomic, Text::TextEncoding::Utf8);   // finding 2.12
            break;
        case TextBannerAction::Reload:
            m_reloadFailedAt.reset();   // the user asked: a failure is always said
            ReloadFromDisk();
            break;
        case TextBannerAction::KeepMine:
            KeepMine();
            break;
        case TextBannerAction::Cancel:
        case TextBannerAction::Dismiss:
            m_pendingSaveAs.reset();
            m_banner = {};
            break;
        case TextBannerAction::EnableEditing:
            if (m_banner.kind == TextBannerKind::Locked)
                SetReadOnlyLock(false);
            break;
        }
        if (m_locked && m_banner.kind == TextBannerKind::None)
            m_banner = LockBanner();   // a dismissed save/disk banner hands the strip back to the lock
    }

    void TextDocument::GoTo(Text::Point at)
    {
        const Text::Rope& text = Model().buffer.Text();
        const std::uint32_t row = std::min(at.row, text.LineCount() - 1);
        const Text::ByteOffset o = std::min<Text::ByteOffset>(text.LineStart(row) + at.col, text.LineEnd(row));
        Text::TextCommands(Model().buffer, Model().selections, DefaultEditContext(Model()))
            .SetSelections({ Text::Selection{ 0, o, o, std::nullopt } });
        Text::FoldCommands::RevealSelections(Model().folds, Model().display, Model().selections, text);   // TE4-12: landing in a fold opens it
        View().RevealOffset(o, true);   // centred (spec s9)
    }

    Text::EditContext TextDocument::MakeEditContext(TextModel& model, std::optional<TextAction> rerun)
    {
        // The editor.text.* editing settings and the model's display map (TE2-11) ...
        Text::EditContext ec = DefaultEditContext(model);
        // ... plus the grammar's word characters and comment tokens.
        if (m_highlight)
            if (const Text::GrammarSnapshot g = m_highlight->Grammar())
            {
                const Text::GrammarDesc& d = g->Rules().Desc();
                ec.wordChars = Text::WordChars::FromSpec(d.wordChars);
                ec.comment = Text::CommentTokens{ d.lineComment, d.blockCommentBegin, d.blockCommentEnd };
            }
        ec.confirmCursors = [this, rerun](std::size_t requested)
        {
            if (m_cursorsGranted) return true;
            if (rerun)
                m_cursorQuestion = CursorQuestion{ *rerun, requested };   // a Yes re-runs the action
            else                                                          // typing / vim: nothing to re-run, say why
                ShowNote(std::format("Not added: {} cursors is more than editor.text.maxCursors ({}).",
                                     requested, Arcane::Settings<TextSettings>().maxCursors));
            return false;
        };
        return ec;
    }

    void TextDocument::AnswerCursorQuestion(bool yes)
    {
        const std::optional<CursorQuestion> q = std::exchange(m_cursorQuestion, std::nullopt);
        if (!q || !yes) return;
        m_cursorsGranted = true;
        RunTextAction(q->action);
        m_cursorsGranted = false;
    }

    void TextDocument::RunTextAction(TextAction action)
    {
        TextEditorView& view = View();
        TextModel& model = Model();
        Text::TextBuffer& buf = Buffer();
        Text::SelectionSet& sels = model.selections;
        Text::TextCommands cmd(buf, sels, MakeEditContext(model, action));   // a refused cursor count re-runs `action` on Yes
        const auto page = static_cast<std::uint32_t>(std::max(1, view.PageRows()));
        switch (action)
        {
        case TextAction::WordLeft:                  cmd.MoveWordLeft(false); break;
        case TextAction::WordRight:                 cmd.MoveWordRight(false); break;
        case TextAction::SelectWordLeft:            cmd.MoveWordLeft(true); break;
        case TextAction::SelectWordRight:           cmd.MoveWordRight(true); break;
        case TextAction::LineStart:                 cmd.MoveLineStart(false); break;
        case TextAction::LineEnd:                   cmd.MoveLineEnd(false); break;
        case TextAction::SelectLineStart:           cmd.MoveLineStart(true); break;
        case TextAction::SelectLineEnd:             cmd.MoveLineEnd(true); break;
        case TextAction::DocumentStart:             cmd.MoveDocumentStart(false); break;
        case TextAction::DocumentEnd:               cmd.MoveDocumentEnd(false); break;
        case TextAction::SelectDocumentStart:       cmd.MoveDocumentStart(true); break;
        case TextAction::SelectDocumentEnd:         cmd.MoveDocumentEnd(true); break;
        case TextAction::PageUp:                    cmd.MovePageUp(page, false); break;
        case TextAction::PageDown:                  cmd.MovePageDown(page, false); break;
        case TextAction::SelectPageUp:              cmd.MovePageUp(page, true); break;
        case TextAction::SelectPageDown:            cmd.MovePageDown(page, true); break;
        case TextAction::AddNextMatch:              cmd.AddNextMatch(); break;
        case TextAction::SelectAllMatches:          cmd.SelectAllMatches(); break;
        case TextAction::SplitSelectionIntoLines:   cmd.SplitSelectionIntoLines(); break;
        case TextAction::AddCursorAbove:            cmd.AddCursorAbove(); break;
        case TextAction::AddCursorBelow:            cmd.AddCursorBelow(); break;
        case TextAction::SelectLine:                cmd.SelectLine(); break;
        case TextAction::DuplicateLine:             if (!ReadOnly()) cmd.DuplicateLines(); break;
        case TextAction::DeleteLine:                if (!ReadOnly()) cmd.DeleteLines(); break;
        case TextAction::MoveLineUp:                if (!ReadOnly()) cmd.MoveLinesUp(); break;
        case TextAction::MoveLineDown:              if (!ReadOnly()) cmd.MoveLinesDown(); break;
        case TextAction::Indent:                    if (!ReadOnly()) cmd.Tab(); break;       // rows indent; else to the next tab stop
        case TextAction::IndentAlt:                 if (!ReadOnly()) cmd.Indent(); break;
        case TextAction::Outdent:
        case TextAction::OutdentAlt:                if (!ReadOnly()) cmd.Outdent(); break;
        case TextAction::ToggleLineComment:         if (!ReadOnly()) cmd.ToggleLineComment(); break;
        case TextAction::ToggleBlockComment:        if (!ReadOnly()) cmd.ToggleBlockComment(); break;
        case TextAction::JoinLines:                 if (!ReadOnly()) cmd.JoinLines(); break;
        case TextAction::ZoomIn:                    view.ZoomBy(1); break;
        case TextAction::ZoomOut:                   view.ZoomBy(-1); break;
        case TextAction::ZoomReset:                 view.ResetZoom(); break;
        case TextAction::ConvertLineEndings:        // spec s3.5: explicit, one undo step, to the dominant style
            if (!ReadOnly())
            {
                NotifyOutsideChange();
                (void)buf.ConvertLineEndings(buf.Eols().Dominant(), sels);
            }
            break;
        // Not dispatched yet: each lands with the task that builds its target.
        case TextAction::ColumnSelectUp:
        case TextAction::ColumnSelectDown:
        case TextAction::ColumnSelectLeft:
        case TextAction::ColumnSelectRight:         break;   // TE4-23 wires text.columnSelect* here
        case TextAction::ExpandSelectionToBrackets:
        case TextAction::GoToMatchingBracket:       break;   // TE4-14 wires text.expandSelectionToBrackets / text.goToMatchingBracket here
        case TextAction::Find:                      m_find->Open(false, sels); m_findUi.focusQuery = true; break;
        case TextAction::Replace:                   m_find->Open(!ReadOnly(), sels); m_findUi.focusQuery = true; break;
        case TextAction::FindNext:
        case TextAction::FindPrevious:
            if (!m_find->IsOpen())
            {
                // F3 with the bar closed opens it on the selection, then moves. Open marks the query new, and the
                // first Update turns a new query into a type-to-search from the selection, which would replace
                // the Next / Previous asked below: run that Update now, so the move is the request left standing.
                m_find->Open(false, sels);
                m_find->Update(MakeFindFrame());
            }
            if (action == TextAction::FindNext) m_find->Next();
            else m_find->Previous();
            break;
        case TextAction::GoToLine:                  break;   // TE4-13 wires text.goToLine here
        case TextAction::Fold:                      // TE4-18 switches the width to the document's own indentation
            Text::FoldCommands::FoldAtCursors(model.folds, model.display, cmd, static_cast<std::uint32_t>(Arcane::Settings<TextSettings>().tabSize));
            break;
        case TextAction::Unfold:                    Text::FoldCommands::UnfoldAtCursors(model.folds, model.display, sels, buf.Text()); break;
        case TextAction::ToggleBookmark:
        case TextAction::NextBookmark:
        case TextAction::PreviousBookmark:          break;   // TE4-15 wires text.toggleBookmark / nextBookmark / previousBookmark here
        case TextAction::Count:                     break;
        }
        // A caret never stays inside a fold (TE4-12), and the primary stays on screen.
        Text::FoldCommands::RevealSelections(model.folds, model.display, sels, buf.Text());
        view.EnsureCursorVisible();
    }

    void TextDocument::RevealPoint(std::uint32_t row, std::uint32_t col)
    {
        GoTo(Text::Point{ row, col });
        View().Focus();
    }

    void TextDocument::NoteMoved(const std::filesystem::path& newPath)
    {
        m_path = newPath;
        m_canonical = CanonicalFilePath(newPath).value_or(newPath);
        if (m_pendingSaveAs && IsSaveBanner(m_banner.kind))
            m_banner = {};         // the failed Save As's banner names the old target: route and banner go together
        m_pendingSaveAs.reset();   // a failed Save As's route belonged to the old identity
        ResetSettleState();        // a replacement or banner stamp seen at the old path is not this one's
        Retitle();
    }

    // ---- external changes (TE2-17, spec s3.5, s5.3, D-R10) ---------------------

    void TextDocument::Tick(double dt)
    {
        m_pollElapsed += dt;
        if (m_pollElapsed < Arcane::Settings<TextSettings>().watchPollSeconds)
            return;
        m_pollElapsed = 0.0;
        PollDisk();
    }

    void TextDocument::PollDisk()
    {
        // The canonical path, never the as-opened spelling: Win32 StatFile does not
        // follow a file symlink (carry f).
        const FileStamp now = StatFile(m_canonical);
        if (SameStamp(now, m_synced.stamp))
        {
            m_pendingStamp.reset();
            return;
        }
        // D-R10: the dirty (or deleted) banner already covers exactly this disk state.
        // A buffer that became clean again does take the change in (below).
        if (m_bannerAck && SameStamp(*m_bannerAck, now) && (Dirty() || !now.exists))
            return;
        const DiskObservation seen = ObserveDisk(now);
        const bool replacement = seen.change == DiskChange::Truncated || seen.change == DiskChange::Rewritten
                              || seen.change == DiskChange::Deleted   || seen.change == DiskChange::Recreated;
        // Fix round 1 (I1): m_heldRaw is the incomplete bytes past the synced end, as last
        // observed. Growth sets it to the tail's incomplete rest (all of it when the tail is
        // only a partial character, nothing when the writer completed it); a replacement
        // clears it -- those bytes are no longer at our end. A save writes it back (never
        // dropping a writer's half character) and syncs short of it.
        if (seen.change == DiskChange::Appended)
            m_heldRaw.assign(std::string_view(seen.tail).substr(CompleteTailLength(seen.tail, Encoding())));
        else if (replacement)
            m_heldRaw.clear();
        if (PartialTailOnly(seen))
            return;   // rev-2 T1: only a partial character past the synced end -- no change yet
        // Appended (and the document's own save) act on the poll that sees them, so a
        // log written without pause still shows each poll's lines (CANON C TE2 #12).
        // A replacement acts once it has SETTLED (D-R10).
        if (replacement && !ReplacementSettled(now))
            return;
        m_pendingStamp.reset();
        ActOnDisk(seen, now);
    }

    std::optional<std::uint64_t> TextDocument::WindowHashBefore(const FileStamp& stamp) const
    {
        if (!stamp.exists)
            return std::nullopt;
        const std::uint64_t start = AppendWindowStart(stamp.size);
        if (std::optional<std::string> w = ReadRangeShared(m_canonical, start, stamp.size - start))
            return HashBytes(*w);
        return std::nullopt;
    }

    bool TextDocument::ReplacementSettled(const FileStamp& now)
    {
        const double t = Now();
        if (!m_pendingStamp)
        {
            m_pendingStamp = now;                          // seen once
            m_pendingWindowHash = WindowHashBefore(now);
            m_pendingSince = t;
            return false;
        }
        if (SameStamp(*m_pendingStamp, now))
            return true;                                   // two consecutive polls agree
        if (now.exists && m_pendingStamp->exists && now.size > m_pendingStamp->size && m_pendingWindowHash
            && WindowHashBefore(*m_pendingStamp) == m_pendingWindowHash)
            return true;                                   // it only GREW past the pending end: the replacement is done, a writer appends
        const double capSeconds = static_cast<double>(Arcane::Settings<TextFollowSettings>().maxDebounceMs) / 1000.0;
        if (t - m_pendingSince >= capSeconds)
            return true;                                   // still changing at the cap: load it as it is now
        m_pendingStamp = now;                              // changed again: wait on the new state; the cap keeps counting from the first sighting
        m_pendingWindowHash = WindowHashBefore(now);
        return false;
    }

    bool TextDocument::PartialTailOnly(const DiskObservation& seen) const
    {
        return seen.change == DiskChange::Appended && CompleteTailLength(seen.tail, Encoding()) == 0;
    }

    bool TextDocument::UnseenChange(const DiskObservation& seen) const
    {
        return seen.change != DiskChange::None && seen.change != DiskChange::SelfSave && !PartialTailOnly(seen);
    }

    bool TextDocument::IsSaveBanner(TextBannerKind kind)
    {
        switch (kind)
        {
        case TextBannerKind::SaveFailed:
        case TextBannerKind::SaveReadOnly:
        case TextBannerKind::SaveAccessDenied:
        case TextBannerKind::SaveInUse:
        case TextBannerKind::SaveHolders:
        case TextBannerKind::SaveRecovery:
        case TextBannerKind::SaveEncodeError:
            return true;
        case TextBannerKind::None:
        case TextBannerKind::ReadOnlyContent:
        case TextBannerKind::ChangedOnDisk:
        case TextBannerKind::DeletedOnDisk:
        case TextBannerKind::Locked:
            return false;
        }
        return false;
    }

    void TextDocument::ResetSettleState()
    {
        m_pendingStamp.reset();
        m_pendingWindowHash.reset();
        m_pendingSince = 0.0;
        m_bannerAck.reset();
        m_reloadFailedAt.reset();
    }

    void TextDocument::ClearDiskBanner()
    {
        if (m_banner.kind == TextBannerKind::ChangedOnDisk || m_banner.kind == TextBannerKind::DeletedOnDisk)
            m_banner = m_locked ? LockBanner() : TextBanner{};   // TE6-12: the strip goes back to the lock
        m_bannerAck.reset();
    }

    TextDocument::DiskObservation TextDocument::ObserveDisk(const FileStamp& now) const
    {
        DiskObservation seen;
        const std::uint64_t oldSize = m_synced.stamp.size;
        std::optional<std::uint64_t> windowHash;
        if (now.exists && m_synced.stamp.exists && now.size > oldSize)
            if (std::optional<std::string> w = ReadRangeShared(m_canonical, AppendWindowStart(oldSize), oldSize - AppendWindowStart(oldSize)))
            {
                seen.window = std::move(*w);
                windowHash = HashBytes(seen.window);
            }
        seen.change = ClassifyDiskChange(m_synced, now, windowHash);
        if (seen.change == DiskChange::Appended)
        {
            if (std::optional<std::string> t = ReadRangeShared(m_canonical, oldSize, now.size - oldSize))
            {
                seen.tail = std::move(*t);
                const std::string_view tail = seen.tail;
                seen.splitsCrLf = TailSplitsCrLf(m_synced.lastUnit, tail.substr(0, CompleteTailLength(tail, Encoding())), Encoding());
            }
            else
                seen.change = DiskChange::Rewritten;   // the tail could not be read: treat it as a replacement
        }
        return seen;
    }

    void TextDocument::ActOnDisk(const DiskObservation& seen, const FileStamp& now)
    {
        if (seen.change != DiskChange::None && seen.change != DiskChange::SelfSave)
            NoteExternalWrite();
        switch (DecideDiskAction(seen.change, Dirty(), ReadOnly(), seen.splitsCrLf))
        {
        case DiskAction::Ignore:
            break;
        case DiskAction::AcceptSelfSave:
            // The file is what our last save wrote, and HandleSaveOutcome already synced
            // to exactly that (finding 2.15), short of any held tail it wrote back. Taking
            // `now` here would count the held bytes as synced; nothing changes.
            break;
        case DiskAction::AppendTail:
            AppendTail(seen.window, seen.tail, now);
            ClearDiskBanner();   // a buffer that became clean again took the change in
            break;
        case DiskAction::SilentReload:
            ReloadFromDisk();    // clears the disk banners and m_bannerAck itself
            break;
        case DiskAction::DirtyBanner:
            // Fix round 1 (M1): a save banner that is up stays up (Save anyway, Retry, ...
            // stay reachable). No m_bannerAck is taken, so the next poll after it closes
            // shows the change.
            if (IsSaveBanner(m_banner.kind))
                break;
            m_pendingSaveAs.reset();   // the banner is replaced: a failed Save As's buttons go with it
            m_banner = TextBanner{ TextBannerKind::ChangedOnDisk, "'" + Name() + "' changed on disk. Reload it (your version "
                "stays one Ctrl+Z away) or keep yours (Save then overwrites the disk)." };
            // D-R10 (finding 2.9): the banner remembers what it showed; m_synced stays the
            // bytes the buffer's clean state equals, so later growth is still Appended.
            m_bannerAck = now;
            break;
        case DiskAction::DeletedBanner:
            if (IsSaveBanner(m_banner.kind))
                break;   // as above: shown once the save banner closes
            m_pendingSaveAs.reset();
            m_banner = TextBanner{ TextBannerKind::DeletedOnDisk, "'" + Name() + "' was deleted on disk. Save recreates it." };
            m_bannerAck = now;
            break;
        }
    }

    void TextDocument::AppendTail(std::string_view window, std::string_view tail, const FileStamp& now)
    {
        // Complete characters only (a UTF-16 unit, a surrogate pair, a UTF-8 sequence);
        // the rest stays on disk and the next poll rereads it from the synced end.
        const std::string_view consumed = tail.substr(0, CompleteTailLength(tail, Encoding()));
        if (consumed.empty())
            return;   // only a partial character so far: the synced stamp stays put
        NotifyOutsideChange();   // rev-2 A10: before AppendExternal (vim ends an open Insert transaction)
        // The tail has no BOM: decode it in the document's known encoding (CANON B2), its
        // breaks folded as DecodeFile folds them, a break-less tail taking the dominant style.
        const Text::DecodedText d = Text::DecodeFragment(consumed, Encoding(), Buffer().Eols().Dominant());
        Buffer().AppendExternal(d.text, d.eols);   // no undo entry, ids unchanged (spec s3.5)
        ++m_appendCount;
        // A tail that is not valid text in this encoding (invalid UTF-8, a lone UTF-16
        // surrogate, a NUL in UTF-8 -> Binary; TE1-11) is kept byte-faithfully above, but the
        // document no longer edits: the same read-only state an open of that content gives.
        if (d.readOnly != Text::ReadOnlyReason::None && m_contentReadOnly == TextReadOnlyReason::None)
        {
            m_contentReadOnly = FromContentReason(d.readOnly);
            RecomputeReadOnly();
            const char* what = m_contentReadOnly == TextReadOnlyReason::Binary      ? "gained NUL bytes"
                             : m_contentReadOnly == TextReadOnlyReason::InvalidUtf8 ? "gained bytes that are not valid UTF-8"
                                                                                     : "gained bytes that are not valid UTF-16";
            if (m_banner.kind == TextBannerKind::None)
            {
                m_pendingSaveAs.reset();
                m_banner = TextBanner{ TextBannerKind::ReadOnlyContent,
                    "'" + Name() + "' " + what + " on disk, so it is read-only now and keeps its bytes exactly. "
                    "If it is a legacy text file, reopen it as Windows-1252." };
            }
        }
        // The synced state advances by the CONSUMED bytes only, so a held-back partial
        // character keeps the synced size behind the file and is read whole next time.
        const std::uint64_t newSize = m_synced.stamp.size + consumed.size();
        std::string joined(window);
        joined.append(consumed);
        const std::size_t keep = static_cast<std::size_t>(std::min<std::uint64_t>(joined.size(), kAppendWindowBytes));
        m_synced.stamp = FileStamp{ true, newSize, now.mtime, now.attributes };
        m_synced.windowHash = HashBytes(std::string_view(joined).substr(joined.size() - keep));
        m_synced.lastUnit = LastUnitOf(consumed, Encoding());
        // Carry (b): the tail began at the synced end, so it began with any held bytes; the
        // consumed part took them into the text. What is still held is the partial rest --
        // a save writes exactly that back, never the old held bytes a second time.
        m_heldRaw.assign(tail.substr(consumed.size()));
    }

    void TextDocument::ReloadFromDisk()
    {
        const ReadOutcome r = ReadFileShared(m_canonical, MaxOpenBytes());
        if (!r.ok)
        {
            // Fix round 1 (M2): the poll retries every second poll; say it once per disk state.
            const FileStamp failedAt = StatFile(m_canonical);
            if (!m_reloadFailedAt || !SameStamp(*m_reloadFailedAt, failedAt))
                ShowNote(r.tooLarge ? "'" + Name() + "' grew past editor.text.openMaxMB; it was not reloaded."
                                    : "Could not reload '" + Name() + "' (Windows error " + std::to_string(r.win32Error) + ").");
            m_reloadFailedAt = failedAt;
            return;
        }
        m_reloadFailedAt.reset();
        NotifyOutsideChange();   // rev-2 A10: before ReloadExternal (vim ends an open Insert transaction)
        // DecodeHolding (carry a): a UTF-16 file caught mid-write (a trailing lone high
        // surrogate or stray byte) holds that tail instead of turning read-only; a Reopen
        // with Encoding choice survives reloads (CurrentDecodeOptions).
        Text::DecodedText d = DecodeHolding(r.bytes, CurrentDecodeOptions());
        const Text::TextEncoding decodedAs = d.encoding;
        const Text::ReadOnlyReason contentReadOnly = d.readOnly;
        const std::size_t heldBytes = d.heldBytes;
        // Finding 2.13 (F3 on the reload path): undo must never put read-only content's raw
        // bytes back as editable text, nor text decoded under another encoding under this one.
        const bool clearHistory = m_contentReadOnly != TextReadOnlyReason::None
                               || contentReadOnly != Text::ReadOnlyReason::None || decodedAs != m_encoding;
        TextModel& model = Model();
        Text::TextBuffer& buffer = Buffer();
        // Cursors are kept by line/column (spec s5.3); the primary stays primary.
        const std::size_t primaryIndex = model.selections.PrimaryIndex();
        std::vector<std::pair<Text::Point, Text::Point>> points;
        {
            const Text::Rope& before = buffer.Text();
            for (const Text::Selection& sel : model.selections.All())
                points.emplace_back(before.OffsetToPoint(sel.anchor), before.OffsetToPoint(sel.head));
        }
        buffer.SetUndoPolicy(ToUndoPolicy(Arcane::Settings<TextSettings>()));   // the live editor.text.undoMemoryMB cap
        // One undoable Other transaction (TE1-10). If the reload's undo step (old and new
        // text) exceeds the cap, TE1 clears the history instead and reports it; the document
        // never clears it itself on that path.
        buffer.ReloadExternal(std::move(d.text), std::move(d.eols), model.selections);
        if (clearHistory)
            buffer.ClearHistory();
        buffer.MarkSaved();   // the buffer equals the file again; undo returns to the previous text
        if (clearHistory)
            ShowNote("Reloaded '" + Name() + "' from disk as " + EncodingLabel(decodedAs) + ". Undo history was cleared: the "
                     "earlier text was read-only content or decoded as a different encoding.");
        else if (buffer.LastReloadClearedHistory())   // the s5.4 note, through the one note channel
            ShowNote("History cleared: '" + Name() + "' was reloaded from disk and the reload's undo step (old and new text) "
                     "is larger than editor.text.undoMemoryMB.");
        const Text::Rope& after = buffer.Text();
        const auto clampPoint = [&](const Text::Point& pt)
        {
            const std::uint32_t row = std::min(pt.row, after.LineCount() - 1);
            const Text::ByteOffset start = after.LineStart(row);
            return std::min<Text::ByteOffset>(start + pt.col, after.LineEnd(row));
        };
        std::vector<Text::Selection> mapped;
        for (const auto& [a, h] : points)
            mapped.push_back(Text::Selection{ 0, clampPoint(a), clampPoint(h), std::nullopt });
        Text::TextCommands(buffer, model.selections, DefaultEditContext(model)).SetSelections(std::move(mapped), primaryIndex);
        SnapSelectionsToCodePoints(model);   // a kept column may fall inside a code point of the new text
        // Finding 2.14: the encoding, the content read-only reason, the synced fingerprint and
        // the banner (ReadOnlyContent, or none) come from the code Open and Reopen run. It
        // also drops a failed Save As's route with the banner it replaces (carry c).
        AdoptDecoded(r, decodedAs, contentReadOnly, heldBytes);
        m_pendingStamp.reset();
        m_bannerAck.reset();   // the buffer equals the file again
    }

    void TextDocument::KeepMine()
    {
        // m_bannerAck keeps the disk state the user chose to overwrite: the poll does not
        // raise the banner again for it, and the next Save overwrites it on purpose.
        m_pendingSaveAs.reset();
        m_banner = {};
    }

    void TextDocument::TakeInUnseenChange()
    {
        // D-R10 (Review Focus F1 c): a CLEAN buffer never overwrites an external change it
        // has not taken in (after Undo back to clean under the dirty banner, Ctrl+S would
        // write the old text over a writer's lines). Take it in first: an append lands now;
        // a replacement not yet settled is reloaded -- the buffer is clean, so nothing is
        // lost and the reload is one Ctrl+Z away.
        if (Dirty())
            return;
        const FileStamp disk = StatFile(m_canonical);
        if (!disk.exists || SameStamp(disk, m_synced.stamp))
            return;
        PollDisk();
        if (Dirty())
            return;
        const FileStamp after = StatFile(m_canonical);
        // Rev-2 T1: a partial character past the synced end (a held odd UTF-16 byte) and
        // our own save (a held tail written back) are no unseen change -- no reload for them.
        if (after.exists && !SameStamp(after, m_synced.stamp) && UnseenChange(ObserveDisk(after)))
            ReloadFromDisk();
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

    void TextDocument::ApplySharedVerbs(const TextSharedVerbs& v, bool& requestClose)
    {
        TextModel& model = Model();
        Text::TextCommands cmds(Buffer(), model.selections, DefaultEditContext(model));
        bool moved = false;
        if (v.undo && !ReadOnly())
            moved |= cmds.Undo();
        if (v.redo && !ReadOnly())
            moved |= cmds.Redo();
        if (v.copy || v.cut)
        {
            const std::vector<std::string> parts = cmds.CopySelections();
            if (std::any_of(parts.begin(), parts.end(), [](const std::string& s) { return !s.empty(); }))
            {
                CopyToClipboard(m_services.clipboard, parts);
                if (v.cut && !ReadOnly())
                {
                    cmds.DeleteSelections();
                    moved = true;
                }
            }
        }
        if (v.paste && !ReadOnly() && m_services.clipboard.get)
        {
            const std::string clip = NormalizeClipboardText(m_services.clipboard.get());
            if (!clip.empty())
            {
                // One part per cursor (equal counts distribute, else the whole text at each); one undo step.
                const std::vector<std::string> perCursor = PasteForCursors(clip, model.selections.Size());
                cmds.InsertPerSelection(perCursor);
                moved = true;
            }
        }
        if (moved)
            View().RevealOffset(model.selections.Primary().head, false);
        if (v.close)
            requestClose = true;
    }

    void TextDocument::Draw(bool& requestClose)
    {
        bool open = true;
        const bool visible = ImGui::Begin(m_windowLabel.c_str(), &open, Dirty() ? ImGuiWindowFlags_UnsavedDocument : 0);
        ImGui::SetItemTooltip("%s", m_canonicalUtf8.c_str());   // the tab (or title bar) is LastItemData after Begin
        if (!visible)
        {
            m_windowFocused = false;
            // A hidden tab is not drawn, so the view cannot notice it lost the keyboard:
            // hand command mode and the IME back here (ledger carry a).
            m_view->DropKeyboard();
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
        if (m_find->IsOpen())
        {
            const FindBarFrame f = MakeFindFrame();
            m_find->Update(f);
            if (DrawFindBar(*m_find, f, m_findUi).closeRequested)
            {
                m_find->Close();
                m_view->Focus();
            }
        }
        UpdateHighlightForViews();   // one BeginFrame per frame, before any view asks for rows (TE3-30)
        if (Arcane::Text::HighlightCache* h = Highlight())   // TE4-12: null = no syntax service or cache yet: no marker folds
            Arcane::Text::RefreshMarkerFolds(Model().folds, *h, Model().markerGeneration);
        m_view->Draw("##text", ImVec2(0.0f, 0.0f), ReadOnly());
        bool closeVerb = false;
        // AltGr held is text, never a chord (spec s5.5): no shared verb and no text.* row fires.
        const bool altGr = TextInputHook::Get().Layout().hasAltGr && ImGui::IsKeyDown(ImGuiKey_RightAlt);
        if (m_view->KeyboardActive() && !altGr)
        {
            ApplySharedVerbs(ReadTextSharedVerbs(keys), closeVerb);
            // TE4-24. One cursor question at a time: no text.* row runs while one is waiting for its answer.
            if (!m_cursorQuestion && !m_find->PendingCursorConfirmation())
                DispatchTextActions(keys, *this);
        }
        // A command stopped at editor.text.maxCursors (Alt+F3, Ctrl+D, Ctrl+Alt+Up/Down) asks with TE4-11's
        // modal; Create cursors re-runs it past the limit. Drawn every frame so a cleared question closes it.
        if (const std::optional<bool> yes = DrawCursorConfirmModal(m_cursorQuestion.has_value(), m_cursorQuestion ? m_cursorQuestion->count : 0,
                                                                   Arcane::Settings<TextSettings>().maxCursors))
            AnswerCursorQuestion(*yes);
        ImGui::End();
        requestClose = !open || closeVerb;
    }
}
