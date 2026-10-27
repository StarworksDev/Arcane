#include <Arcane/Text/Core/TextBuffer.hpp>

#include <Arcane/Base/Log.hpp>
#include <Arcane/Core/Constant.hpp>

#include <algorithm>
#include <cassert>
#include <chrono>
#include <utility>

namespace Arcane::Text
{
    namespace
    {
        ARC_CONSTANT("capacity hint: edit-log entries kept for EditsSince; an older consumer sees EditLogCovers() == false and invalidates everything")
        constexpr std::size_t kEditLogKeep = 4096;

        std::uint32_t CountNewlines(std::string_view s) noexcept
        {
            return static_cast<std::uint32_t>(std::count(s.begin(), s.end(), '\n'));
        }

        // In range, sorted, disjoint, strictly increasing begins (spec s3.3).
        bool OpsAreValid(std::span<const EditOp> ops, ByteOffset size, bool checkText) noexcept
        {
            for (std::size_t i = 0; i < ops.size(); ++i)
            {
                if (checkText) assert(ops[i].text.find('\r') == std::string::npos && "EditOp text is LF-only; the caller normalizes");
                const ByteRange r = ops[i].range;
                if (r.begin > r.end || r.end > size) return false;
                if (i > 0 && (r.begin < ops[i - 1].range.end || r.begin <= ops[i - 1].range.begin)) return false;
            }
            return true;
        }
    }

    TextBuffer::TextBuffer() = default;

    TextBuffer::TextBuffer(Rope text, EolMap eols) : m_rope(std::move(text)), m_eols(std::move(eols)) {}

    const Rope& TextBuffer::Text() const { return m_rope; }
    RopeSnapshot TextBuffer::Snapshot() const { return { m_rope, m_version }; }
    std::uint64_t TextBuffer::Version() const { return m_version; }
    std::uint64_t TextBuffer::ChangeId() const { return m_changeId; }
    bool TextBuffer::Dirty() const { return m_changeId != m_savedChangeId; }

    void TextBuffer::MarkSaved()
    {
        assert(!m_notifying && m_depth == 0 && "MarkSaved inside a transaction or an observer callback");
        if (m_notifying || m_depth > 0) return;
        m_savedChangeId = m_changeId;
        BreakUndoGroup();   // a save is a grouping boundary (spec s3.3)
    }

    void TextBuffer::BeginTransaction(const SelectionSet& before) { BeginTransaction(before, TransactionKind::Other); }

    void TextBuffer::BeginTransaction(const SelectionSet& before, TransactionKind kind)
    {
        assert(!m_notifying && "BeginTransaction from an observer callback");
        if (m_notifying) return;
        if (m_depth++ > 0) return;
        m_open.emplace();
        m_open->before = before;
        m_open->kind = kind;
        m_open->idBefore = m_changeId;
    }

    void TextBuffer::EndTransaction(const SelectionSet& after)
    {
        assert(!m_notifying && "EndTransaction from an observer callback");
        assert(m_depth > 0 && "EndTransaction without BeginTransaction");
        if (m_notifying || m_depth == 0 || --m_depth > 0) return;
        UndoEntry entry = std::move(*m_open);
        m_open.reset();
        if (entry.batches.empty() && !entry.eolAfter) return;   // empty transactions are dropped
        entry.after = after;
        Commit(std::move(entry));
    }

    bool TextBuffer::Edit(std::span<const EditOp> ops)
    {
        assert(!m_notifying && "TextBuffer::Edit from an observer callback");
        assert(m_depth > 0 && "TextBuffer::Edit outside a transaction");
        if (m_notifying || m_depth == 0)
        {
            ARC_WARN("TextBuffer::Edit refused: {}", m_notifying ? "called from an observer callback" : "outside a transaction");
            return false;
        }
        if (!OpsAreValid(ops, m_rope.Size(), true))
        {
            assert(false && "EditOp ranges must be in range, sorted, disjoint, with strictly increasing begins");
            ARC_WARN("TextBuffer::Edit refused: ops are out of range, unsorted, overlapping or not strictly increasing");
            return false;
        }
        EditBatch batch = ApplyOps(ops, false);
        if (!batch.records.empty())
        {
            const std::uint64_t now = m_clock();
            if (m_open->batches.empty()) m_open->firstEditMs = now;
            m_open->lastEditMs = now;
            m_open->batches.push_back(std::move(batch));
        }
        return true;
    }

    void TextBuffer::Notify(std::span<const EditShift> edits, std::uint64_t version)
    {
        const std::vector<EditObserver*> snapshot = m_observers;   // Add/RemoveObserver in a callback is safe
        m_notifying = true;
        for (EditObserver* o : snapshot) o->OnBufferEdited(edits, version);
        m_notifying = false;
    }

    void TextBuffer::FlushPending()
    {
        std::vector<PendingNotice> pending = std::move(m_pending);
        m_pending.clear();
        for (const PendingNotice& p : pending) Notify(p.shifts, p.version);
    }

    TextBuffer::EditBatch TextBuffer::ApplyOps(std::span<const EditOp> ops, bool deferNotify)
    {
        EditBatch batch;
        const Rope before = m_rope;
        if (!OpsAreValid(ops, before.Size(), false))
        {
            assert(false && "EditOp ranges must be in range, sorted, disjoint, with strictly increasing begins");
            return batch;
        }
        std::vector<EditShift> shifts;
        std::vector<std::uint32_t> firstRows;
        std::int64_t delta = 0;
        std::int32_t rowDelta = 0;
        std::uint32_t lastRowBefore = 0;
        for (const EditOp& op : ops)
        {
            if (op.range.Empty() && op.text.empty()) continue;   // a no-op records nothing
            EditRecord r;
            r.range = op.range;
            before.CopyTo(op.range, r.oldText);
            r.newText = op.text;
            r.newBegin = static_cast<ByteOffset>(static_cast<std::int64_t>(op.range.begin) + delta);
            delta += static_cast<std::int64_t>(r.newText.size()) - static_cast<std::int64_t>(op.range.Size());
            shifts.push_back({ op.range.begin, op.range.end, r.newText.size() });
            firstRows.push_back(before.OffsetToPoint(op.range.begin).row);
            lastRowBefore = before.OffsetToPoint(op.range.end).row;
            rowDelta += static_cast<std::int32_t>(CountNewlines(r.newText)) - static_cast<std::int32_t>(CountNewlines(r.oldText));
            batch.records.push_back(std::move(r));
        }
        if (batch.records.empty()) return batch;

        // Back to front: an op never moves the offsets or rows of the ops before it.
        for (std::size_t i = batch.records.size(); i-- > 0;)
        {
            const EditRecord& r = batch.records[i];
            m_rope = m_rope.Replace(r.range, r.newText);
            const std::vector<EolException> gone = m_eols.ApplyEdit(firstRows[i], CountNewlines(r.oldText), CountNewlines(r.newText));
            batch.eolRemoved.insert(batch.eolRemoved.end(), gone.begin(), gone.end());
        }

        ++m_version;
        m_log.push_back({ m_version, firstRows.front(), lastRowBefore, rowDelta });
        if (m_log.size() > 2 * kEditLogKeep)
            m_log.erase(m_log.begin(), m_log.end() - static_cast<std::ptrdiff_t>(kEditLogKeep));
        for (AnchorSet* set : m_anchorSets) set->Shift(shifts);
        if (deferNotify) m_pending.push_back({ std::move(shifts), m_version });
        else Notify(shifts, m_version);
        return batch;
    }

    void TextBuffer::ApplyInverse(const EditBatch& batch)
    {
        std::vector<EditOp> ops;
        ops.reserve(batch.records.size());
        for (const EditRecord& r : batch.records)
        {
            const ByteRange range{ r.newBegin, r.newBegin + r.newText.size() };
            if (!ops.empty() && ops.back().range.end == range.begin
                && (ops.back().range.Empty() || ops.back().range.begin == range.begin))
            {
                // Only ops that would collide merge (two adjacent deletions
                // invert to ops at one offset); other touching ops stay apart
                // so anchors between them keep their place.
                ops.back().range.end = range.end;
                ops.back().text += r.oldText;
                continue;
            }
            ops.push_back({ range, r.oldText });
        }
        ApplyOps(ops, true);
        m_eols.Restore(batch.eolRemoved);   // back in pre-batch rows now
    }

    void TextBuffer::ApplyForward(const EditBatch& batch)
    {
        std::vector<EditOp> ops;
        ops.reserve(batch.records.size());
        for (const EditRecord& r : batch.records) ops.push_back({ r.range, r.newText });
        ApplyOps(ops, true);
    }

    std::uint64_t TextBuffer::SteadyNowMs()
    {
        return static_cast<std::uint64_t>(
            std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
    }

    void TextBuffer::SetUndoPolicy(const UndoPolicy& policy)
    {
        m_policy = policy;
        EnforceMemoryCap();
    }

    void TextBuffer::SetClock(Clock clock) { m_clock = clock ? std::move(clock) : Clock(&TextBuffer::SteadyNowMs); }

    std::uint64_t TextBuffer::Weigh(const UndoEntry& entry)
    {
        std::uint64_t bytes = sizeof(UndoEntry) + (entry.before.Size() + entry.after.Size()) * sizeof(Selection);
        for (const EditBatch& b : entry.batches)
        {
            bytes += sizeof(EditBatch) + b.eolRemoved.size() * sizeof(EolException);
            for (const EditRecord& r : b.records) bytes += sizeof(EditRecord) + r.oldText.size() + r.newText.size();
        }
        if (entry.eolBefore) bytes += entry.eolBefore->MemoryBytes();
        if (entry.eolAfter) bytes += entry.eolAfter->MemoryBytes();
        return bytes;
    }

    bool TextBuffer::CanMerge(const UndoEntry& entry) const
    {
        if (entry.kind == TransactionKind::Other || m_policy.groupMs == 0 || m_undo.empty()) return false;
        const UndoEntry& top = m_undo.back();
        if (top.sealed || top.kind != entry.kind || top.eolAfter || entry.eolAfter) return false;
        if (entry.firstEditMs < top.lastEditMs || entry.firstEditMs - top.lastEditMs > m_policy.groupMs) return false;
        return top.after == entry.before;   // the cursor did not move between them
    }

    void TextBuffer::Commit(UndoEntry&& entry)
    {
        m_redo.clear();
        m_redoBytes = 0;
        entry.idAfter = ++m_lastIssuedId;
        m_changeId = entry.idAfter;
        const std::uint64_t bytes = Weigh(entry);
        entry.bytes = bytes;
        if (CanMerge(entry))
        {
            UndoEntry& top = m_undo.back();
            for (EditBatch& b : entry.batches) top.batches.push_back(std::move(b));
            top.after = std::move(entry.after);
            top.idAfter = entry.idAfter;
            top.lastEditMs = entry.lastEditMs;
            top.bytes += bytes;
        }
        else
        {
            m_undo.push_back(std::move(entry));
        }
        m_undoBytes += bytes;
        EnforceMemoryCap();
    }

    void TextBuffer::EnforceMemoryCap()
    {
        // The oldest undo entries go first: the far past is worth least. This
        // includes the entry just committed when it alone exceeds the cap.
        while (m_undoBytes + m_redoBytes > m_policy.memoryBytes && !m_undo.empty())
        {
            m_undoBytes -= m_undo.front().bytes;
            m_undo.pop_front();
            ++m_dropped;
        }
        // Redo can still be over the cap when the cap was LOWERED (SetUndoPolicy)
        // while undo had moved history onto the redo stack. Then the FAR end of
        // the redo chain goes: m_redo.back() is the next redo and m_redo.front()
        // the furthest, so dropping from the front keeps every remaining redo
        // reachable, in order.
        while (m_undoBytes + m_redoBytes > m_policy.memoryBytes && !m_redo.empty())
        {
            m_redoBytes -= m_redo.front().bytes;
            m_redo.erase(m_redo.begin());
            ++m_dropped;
        }
    }

    bool TextBuffer::Undo(SelectionSet& sels)
    {
        assert(!m_notifying && "Undo from an observer callback");
        if (m_notifying || m_depth > 0 || m_undo.empty()) return false;
        UndoEntry entry = std::move(m_undo.back());
        m_undo.pop_back();
        m_undoBytes -= entry.bytes;
        for (auto it = entry.batches.rbegin(); it != entry.batches.rend(); ++it) ApplyInverse(*it);
        if (entry.eolBefore) m_eols = *entry.eolBefore;
        m_changeId = entry.idBefore;
        sels = entry.before;
        entry.sealed = true;
        m_redoBytes += entry.bytes;
        m_redo.push_back(std::move(entry));
        // An undo is a grouping boundary for the entry it UNCOVERS too: type "a",
        // Backspace, Ctrl+Z, then "b" within the window must not merge "b" into "a".
        BreakUndoGroup();
        FlushPending();
        return true;
    }

    bool TextBuffer::Redo(SelectionSet& sels)
    {
        assert(!m_notifying && "Redo from an observer callback");
        if (m_notifying || m_depth > 0 || m_redo.empty()) return false;
        UndoEntry entry = std::move(m_redo.back());
        m_redo.pop_back();
        m_redoBytes -= entry.bytes;
        for (const EditBatch& b : entry.batches) ApplyForward(b);
        if (entry.eolAfter) m_eols = *entry.eolAfter;
        m_changeId = entry.idAfter;
        sels = entry.after;
        m_undoBytes += entry.bytes;
        m_undo.push_back(std::move(entry));
        BreakUndoGroup();   // typing after a redo starts a new step
        FlushPending();
        return true;
    }

    void TextBuffer::BreakUndoGroup()
    {
        if (!m_undo.empty()) m_undo.back().sealed = true;
    }

    std::span<const EditLogEntry> TextBuffer::EditsSince(std::uint64_t version) const
    {
        const auto it = std::upper_bound(m_log.begin(), m_log.end(), version,
                                         [](std::uint64_t v, const EditLogEntry& e) { return v < e.version; });
        return { it, m_log.end() };
    }

    bool TextBuffer::EditLogCovers(std::uint64_t version) const noexcept
    {
        if (version >= m_version) return true;
        return !m_log.empty() && m_log.front().version <= version + 1;
    }

    void TextBuffer::RegisterAnchors(AnchorSet& set)
    {
        if (std::find(m_anchorSets.begin(), m_anchorSets.end(), &set) == m_anchorSets.end()) m_anchorSets.push_back(&set);
    }

    void TextBuffer::UnregisterAnchors(AnchorSet& set) noexcept
    {
        std::erase(m_anchorSets, &set);
    }

    void TextBuffer::AddObserver(EditObserver& observer)
    {
        if (std::find(m_observers.begin(), m_observers.end(), &observer) == m_observers.end()) m_observers.push_back(&observer);
    }

    void TextBuffer::RemoveObserver(EditObserver& observer) noexcept
    {
        std::erase(m_observers, &observer);
    }
}
