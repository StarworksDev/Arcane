#pragma once

// The text buffer (spec s3.3, s3.5, s4.4): the rope plus edits, nested
// transactions, undo/redo carrying the selections before and after, the dirty
// flag, the version every cache keys on, and the edit log the highlighter maps
// worker results forward through. Line endings travel beside the text in an
// EolMap and come back exactly on undo.
//
// version  -- bumps once per applied batch (edit, undo, redo; appends and
//             reloads too, TE1-10). Caches and snapshots key on it.
// changeId -- names a document STATE undo can reach. Dirty() compares it with
//             the id MarkSaved recorded.
//
// Only TextCommands (and the external-change entry points) call Edit (spec s2.1).

#include <Arcane/Text/Core/Anchor.hpp>
#include <Arcane/Text/Core/EolMap.hpp>
#include <Arcane/Text/Core/Rope.hpp>
#include <Arcane/Text/Core/Selection.hpp>
#include <Arcane/Modules/ArcaneTextApi.hpp>

#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace Arcane::Text
{
    struct EditOp
    {
        ByteRange   range;
        std::string text;   // '\n' line breaks only; the caller normalizes
    };

    // One applied op: its range before the batch, the bytes it removed and
    // inserted, and where it begins after the batch.
    struct EditRecord
    {
        ByteRange   range;
        std::string oldText;
        std::string newText;
        ByteOffset  newBegin = 0;
    };

    struct EditLogEntry
    {
        std::uint64_t version;         // the version this batch produced
        std::uint32_t firstRow;        // the first row it touched (pre-batch)
        std::uint32_t lastRowBefore;   // the last row it touched (pre-batch)
        std::int32_t  rowDelta;        // net line-break change
    };

    enum class TransactionKind : std::uint8_t { Other, Typing, Deleting };

    // Observers must not mutate the buffer: read-only access only. Edit,
    // Begin/EndTransaction, Undo, Redo and MarkSaved from a callback are
    // refused. Add/RemoveObserver from a callback is safe: notification walks
    // a snapshot of the list, so an observer removed during a pass may still
    // receive that pass's in-flight call. An observer must be removed before
    // it is destroyed.
    class ARC_TEXT_API EditObserver   // exported like ArcaneEdit's ICommand: the exe derives from it
    {
    public:
        virtual ~EditObserver() = default;
        // After every applied batch, with its shifts in pre-batch coordinates.
        // For Undo/Redo the call comes after the whole step is final (text,
        // Eols(), ChangeId(), Dirty()).
        virtual void OnBufferEdited(std::span<const EditShift> edits, std::uint64_t version) = 0;
    };

    // Undo history policy (spec s3.3). The defaults equal editor.text.undoGroupMs /
    // undoMemoryMB (TextSettingsTest pins it); the editor passes the published
    // values through Editor::ToUndoPolicy.
    struct UndoPolicy
    {
        std::uint32_t groupMs = 300;                                       // typing within this window is one step; 0 = never merge
        std::uint64_t memoryBytes = std::uint64_t(64) * 1024 * 1024;      // undo + redo bytes kept per document
    };

    class ARC_TEXT_API TextBuffer
    {
    public:
        TextBuffer();
        // The default EolMap is LF-dominant with no exceptions (CANON A2), so
        // TextBuffer(Rope::FromUtf8("...")) is the short form for LF text.
        explicit TextBuffer(Rope text, EolMap eols = {});
        TextBuffer(const TextBuffer&) = delete;
        TextBuffer& operator=(const TextBuffer&) = delete;

        const Rope& Text() const;
        RopeSnapshot Snapshot() const;
        [[nodiscard]] const EolMap& Eols() const noexcept { return m_eols; }
        std::uint64_t Version() const;
        std::uint64_t ChangeId() const;
        bool Dirty() const;
        void MarkSaved();

        void BeginTransaction(const SelectionSet& before);
        void BeginTransaction(const SelectionSet& before, TransactionKind kind);
        void EndTransaction(const SelectionSet& after);
        [[nodiscard]] bool InTransaction() const noexcept { return m_depth > 0; }
        // Sorted, non-overlapping; inside a transaction. true: applied (a
        // no-op batch counts); false: refused (invalid batch, outside a
        // transaction, or while observers are being notified) -- logged, and
        // an assert in Debug.
        bool Edit(std::span<const EditOp> ops);

        bool Undo(SelectionSet& sels);
        bool Redo(SelectionSet& sels);
        [[nodiscard]] bool CanUndo() const noexcept { return m_depth == 0 && !m_undo.empty(); }
        [[nodiscard]] bool CanRedo() const noexcept { return m_depth == 0 && !m_redo.empty(); }
        void BreakUndoGroup();
        [[nodiscard]] std::size_t UndoDepth() const noexcept { return m_undo.size(); }
        [[nodiscard]] std::size_t RedoDepth() const noexcept { return m_redo.size(); }

        using Clock = std::function<std::uint64_t()>;   // monotonic milliseconds
        void SetUndoPolicy(const UndoPolicy& policy);    // applies the cap at once
        [[nodiscard]] const UndoPolicy& GetUndoPolicy() const noexcept { return m_policy; }
        void SetClock(Clock clock);                       // tests inject one; default steady_clock
        [[nodiscard]] std::uint64_t UndoBytes() const noexcept { return m_undoBytes + m_redoBytes; }
        [[nodiscard]] std::uint64_t DroppedUndoEntries() const noexcept { return m_dropped; }
        // Const diagnostic for invariant checks: re-weighs every entry on both stacks.
        // Always equals UndoBytes() (tests pin it); not for production paths.
        [[nodiscard]] std::uint64_t RecomputeUndoBytes() const;

        // spec s3.5: not an undo entry; changeId and savedChangeId unchanged; version bumps.
        // The caller decides WHEN (clean or read-only documents only, TE2/TE6).
        // Every function below is refused (assert + early return) inside a
        // transaction or an observer callback.
        void AppendExternal(std::string_view tail);                           // every new break takes the dominant style
        void AppendExternal(std::string_view tail, const EolMap& tailEols);   // tailEols row i = the tail's i-th break
        // spec s5.3: one undoable transaction (old text -> new text), trimmed to the changed middle.
        void ReloadExternal(std::string newText, const SelectionSet& before); // dominant style kept, no exceptions
        void ReloadExternal(std::string newText, EolMap newEols, const SelectionSet& before);
        [[nodiscard]] bool LastReloadClearedHistory() const noexcept { return m_lastReloadClearedHistory; }
        // spec s3.5: rewrites every line ending as `style` in one undo step (dirty, no text change).
        bool ConvertLineEndings(Eol style, const SelectionSet& sels);
        // CANON A2 / spec s3.5 (amended): drops every undo and redo entry. The text,
        // EolMap, version, changeId and savedChangeId are untouched (dirty stays
        // dirty). Reopen with Encoding (TE2-15) calls it after ReloadExternal.
        void ClearHistory();

        // The returned span is invalidated by the next edit.
        std::span<const EditLogEntry> EditsSince(std::uint64_t version) const;
        [[nodiscard]] bool EditLogCovers(std::uint64_t version) const noexcept;   // false: invalidate everything

        // An AnchorSet / EditObserver must be unregistered before it is destroyed.
        void RegisterAnchors(AnchorSet& set);
        void UnregisterAnchors(AnchorSet& set) noexcept;
        void AddObserver(EditObserver& observer);
        void RemoveObserver(EditObserver& observer) noexcept;

    private:
        struct EditBatch
        {
            std::vector<EditRecord>   records;
            std::vector<EolException> eolRemoved;   // the exceptions its deleted breaks carried (pre-batch rows)
        };

        struct UndoEntry
        {
            std::vector<EditBatch> batches;
            SelectionSet before, after;
            std::uint64_t idBefore = 0, idAfter = 0;
            TransactionKind kind = TransactionKind::Other;
            std::optional<EolMap> eolBefore, eolAfter;   // whole-map changes (convert, reload)
            bool sealed = false;                          // a boundary followed it: it never merges again
            std::uint64_t firstEditMs = 0, lastEditMs = 0;
            std::uint64_t bytes = 0;   // Weigh(): what this entry costs against the cap
            // Whole-map entries (reload, convert): the line breaks the rope held
            // before and after this entry. Breaks past these counts were appended
            // later, outside history (AppendExternal), and keep their own styles.
            std::uint32_t breaksBefore = 0, breaksAfter = 0;
        };

        EditBatch ApplyOps(std::span<const EditOp> ops, bool deferNotify);
        void Notify(std::span<const EditShift> edits, std::uint64_t version);
        void FlushPending();
        void ApplyInverse(const EditBatch& batch);
        void ApplyForward(const EditBatch& batch);
        void Commit(UndoEntry&& entry);
        [[nodiscard]] bool CanMerge(const UndoEntry& entry) const;
        void EnforceMemoryCap();
        [[nodiscard]] static std::uint64_t Weigh(const UndoEntry& entry);
        static std::uint64_t SteadyNowMs();
        void RestoreWholeMap(const EolMap& recorded, std::uint32_t recordedBreaks);

        Rope m_rope;
        EolMap m_eols;
        std::uint64_t m_version = 0;
        std::uint64_t m_changeId = 0;
        std::uint64_t m_savedChangeId = 0;
        std::uint64_t m_lastIssuedId = 0;
        std::deque<UndoEntry> m_undo;
        std::vector<UndoEntry> m_redo;
        std::optional<UndoEntry> m_open;   // the outermost transaction being built
        int m_depth = 0;
        bool m_notifying = false;
        struct PendingNotice { std::vector<EditShift> shifts; std::uint64_t version; };
        std::vector<PendingNotice> m_pending;   // Undo/Redo notices, flushed once the step is final
        std::vector<EditLogEntry> m_log;
        std::vector<AnchorSet*> m_anchorSets;
        std::vector<EditObserver*> m_observers;
        UndoPolicy m_policy;
        Clock m_clock = &TextBuffer::SteadyNowMs;
        std::uint64_t m_undoBytes = 0;
        std::uint64_t m_redoBytes = 0;
        std::uint64_t m_dropped = 0;
        bool m_lastReloadClearedHistory = false;
    };
}
