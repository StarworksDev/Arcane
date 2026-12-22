#include "TextEditor/View/FindBarModel.hpp"

#include <Arcane/Text/Core/SearchForward.hpp>
#include <Arcane/Text/Core/TextCommands.hpp>

#include <algorithm>
#include <format>
#include <utility>

namespace Arcane::Editor
{
    namespace
    {
        Text::ByteRange Ordered(const Text::Selection& s) { return { std::min(s.anchor, s.head), std::max(s.anchor, s.head) }; }
    }

    FindBarModel::FindBarModel(Text::TextBuffer& buffer) : m_buffer(buffer) { m_buffer.RegisterAnchors(m_scope); }

    FindBarModel::~FindBarModel()
    {
        m_worker.CancelAll();
        m_buffer.UnregisterAnchors(m_scope);
    }

    void FindBarModel::Open(bool replace, const Text::SelectionSet& sels)
    {
        m_open = true;
        m_replaceMode = replace && !m_readOnly;
        const Text::ByteRange r = Ordered(sels.Primary());
        m_searchStart = r.begin;
        if (r.end > r.begin)
        {
            const Text::Rope& rope = m_buffer.Text();
            if (rope.OffsetToPoint(r.begin).row == rope.OffsetToPoint(r.end).row)
            {
                std::string text;
                rope.CopyTo(r, text);
                SetQueryText(std::move(text));
            }
            else
            {
                SetInSelection(true, sels);
            }
        }
        m_dirty = true;
    }

    void FindBarModel::Open(std::string query, bool replace)
    {
        m_open = true;
        m_replaceMode = replace && !m_readOnly;
        SetQueryText(std::move(query));
        m_dirty = true;
    }

    void FindBarModel::SetReadOnly(bool on)
    {
        m_readOnly = on;
        if (on)
        {
            m_replaceMode = false;
            m_worker.Cancel(Text::SearchJobKind::ReplaceAll);
            m_replaceAllTicket = 0;
            if (m_request == Request::Replace || m_request == Request::ReplaceAll) m_request = Request::None;
        }
    }

    void FindBarModel::Close()
    {
        m_open = false;
        m_worker.CancelAll();
        m_findTicket = m_replaceAllTicket = m_cursorsTicket = m_countTicket = 0;
        m_visible.clear();
        m_active.reset();
        m_pendingCursors.clear();
        m_request = Request::None;
        m_countKey = CountKey{};
    }

    void FindBarModel::SetQueryText(std::string text)
    {
        if (text == m_query.text) return;
        m_query.text = std::move(text);
        m_dirty = true;
    }
    void FindBarModel::SetRegex(bool on)         { if (on != m_query.regex)         { m_query.regex = on;         m_dirty = true; } }
    void FindBarModel::SetCaseSensitive(bool on) { if (on != m_query.caseSensitive) { m_query.caseSensitive = on; m_dirty = true; } }
    void FindBarModel::SetWholeWord(bool on)     { if (on != m_query.wholeWord)     { m_query.wholeWord = on;     m_dirty = true; } }

    void FindBarModel::SetInSelection(bool on, const Text::SelectionSet& sels)
    {
        m_scope.Clear();
        m_scopeIds.clear();
        if (on)
            for (const Text::Selection& s : sels.All())
                if (s.anchor != s.head)
                {
                    const Text::ByteRange r = Ordered(s);
                    m_scopeIds.emplace_back(m_scope.Add(Text::Anchor{ r.begin, Text::Bias::Right }),   // insertions at the edges stay outside
                                            m_scope.Add(Text::Anchor{ r.end, Text::Bias::Left }));
                }
        m_inSelection = !m_scopeIds.empty();
        m_dirty = true;
    }

    std::optional<Text::ByteRange> FindBarModel::ActiveMatch() const noexcept
    {
        if (m_active && m_activeSnap.version == m_buffer.Version()) return m_active;
        return std::nullopt;   // Update() carries it to a new version (or drops it) before anything reads it
    }

    std::span<const std::uint32_t> FindBarModel::Buckets() const noexcept
    {
        return m_count ? std::span<const std::uint32_t>(m_count->buckets) : std::span<const std::uint32_t>{};
    }

    std::string FindBarModel::CountText() const
    {
        if (m_query.text.empty() || !m_compiled.Valid()) return {};
        const std::optional<Text::ByteRange> active = ActiveMatch();
        if (!m_count) return active ? "? of ..." : "...";             // D-R4: only before any count applied for this query
        const std::string approx = m_count->approximate ? "~" : "";
        const std::string plus = m_count->status == Text::SearchStatus::Complete ? "" : "+";
        if (m_count->total == 0 && !m_count->approximate) return "No results";
        if (active && m_activeIndex > 0) return std::format("{} of {}{}{}", m_activeIndex, approx, m_count->total, plus);
        return std::format("{}{}{} {}", approx, m_count->total, plus, m_count->total == 1 ? "result" : "results");
    }

    Text::SearchJob FindBarModel::Job(Text::SearchJobKind kind, const Text::RopeSnapshot& snap, const FindBarFrame& f) const
    {
        Text::SearchJob j;
        j.kind = kind;
        j.snapshot = snap;
        j.query = m_compiled;
        j.limits = f.limits;
        return j;
    }

    void FindBarModel::Recompile(const FindBarFrame& f, const Text::RopeSnapshot& snap)
    {
        Text::SearchQuery q = m_query;
        q.scope.clear();
        if (m_inSelection)
            for (const auto& [begin, end] : m_scopeIds) q.scope.push_back({ m_scope.Get(begin).offset, m_scope.Get(end).offset });
        m_scopeVersion = snap.version;
        // Only the in-selection anchors moved (an edit, not the user): when the ranges came out the
        // same -- a Follow append past them -- the query, its count and its results all still stand.
        if (!m_dirty && Text::TextSearch::NormalizeScope(q.scope) == m_compiled.scope) return;
        m_compiled = Text::TextSearch::Compile(q, f.wordChars);
        m_error = m_compiled.error;
        ++m_generation;
        m_cache.Invalidate();
        m_worker.Cancel(Text::SearchJobKind::Count);                 // a count of the old query must not land as this one's
        m_countTicket = 0;
        m_count.reset();                                             // a new question: "..." until its first count
        m_activeIndex = 0;
        m_visible.clear();
        if (m_dirty)
        {
            // rev-2 4.4: anything still in flight answers the OLD query -- it must never land.
            m_worker.Cancel(Text::SearchJobKind::Find);
            m_worker.Cancel(Text::SearchJobKind::ReplaceAll);
            m_worker.Cancel(Text::SearchJobKind::Cursors);
            m_findTicket = m_replaceAllTicket = m_cursorsTicket = 0;
            m_pendingCursors.clear();
            m_active.reset();
            if (m_compiled.Valid()) m_request = Request::Incremental;   // type-to-search: from where the bar opened
        }
        m_dirty = false;
    }

    std::optional<Text::ByteRange> FindBarModel::ToNow(Text::ByteRange range, const Text::RopeSnapshot& from) const
    {
        if (from.version == m_buffer.Version()) return range;
        const std::optional<std::span<const Text::EditLogEntry>> edits = Text::EditsSinceCovered(m_buffer, from.version);
        if (!edits) return std::nullopt;                             // a log gap: nothing can be carried
        return Text::MapRangeForward(range, from.rope, *edits, m_buffer.Text());
    }

    void FindBarModel::SetActive(Text::ByteRange r, const Text::RopeSnapshot& now)
    {
        m_active = r;
        m_activeSnap = now;
    }

    // D-R4: the active match and a multi-line query's visible matches follow the text to `now`;
    // a match whose row an edit touched is dropped. Then the count's index is re-checked.
    void FindBarModel::CarryForward(const Text::RopeSnapshot& now)
    {
        if (m_active && m_activeSnap.version != now.version)
        {
            const std::optional<Text::ByteRange> moved = ToNow(*m_active, m_activeSnap);
            if (moved) SetActive(*moved, now);
            else m_active.reset();
        }
        if (m_compiled.multiline && !m_visible.empty() && m_visibleSnap.version != now.version)
        {
            std::vector<Text::ByteRange> kept;
            for (const Text::ByteRange& v : m_visible)
                if (const std::optional<Text::ByteRange> moved = ToNow(v, m_visibleSnap)) kept.push_back(*moved);
            m_visible = std::move(kept);
            m_visibleSnap = now;
        }
        // The count indexes the active match when it was computed for it and nothing above it changed.
        m_activeIndex = 0;
        const std::optional<Text::ByteRange> active = ActiveMatch();
        if (!active || !m_count || !m_count->current || m_count->currentIndex == 0) return;
        if (m_count->snapshot.version == now.version)
        {
            if (*m_count->current == active->begin) m_activeIndex = m_count->currentIndex;
            return;
        }
        const std::optional<std::span<const Text::EditLogEntry>> edits = Text::EditsSinceCovered(m_buffer, m_count->snapshot.version);
        if (!edits) return;
        const std::optional<Text::EditedRows> span = Text::EditedRowSpan(*edits, m_count->snapshot.rope.LineCount());
        if (span && m_count->snapshot.rope.OffsetToPoint(*m_count->current).row < span->first && *m_count->current == active->begin)
            m_activeIndex = m_count->currentIndex;                   // above every edit: the matches before it are the same
    }

    void FindBarModel::Update(const FindBarFrame& f)
    {
        if (!m_open || !f.selections) return;
        Text::RopeSnapshot snap = m_buffer.Snapshot();
        if (m_dirty || (m_inSelection && snap.version != m_scopeVersion)) Recompile(f, snap);
        CarryForward(snap);
        while (std::optional<Text::SearchJobResult> r = m_worker.Poll()) Apply(*r, f);
        ProcessConfirmation(f);
        ProcessRequest(f);
        snap = m_buffer.Snapshot();                                  // a replace may have edited
        CarryForward(snap);
        if (m_compiled.Valid() && !m_compiled.multiline)
        {
            const std::span<const Text::ByteRange> v = m_cache.Get(snap, m_compiled, m_generation, f.firstVisibleRow, f.lastVisibleRow, f.limits);
            m_visible.assign(v.begin(), v.end());
            if (m_cache.Status() == Text::SearchStatus::MatchLimitHit) m_error = m_cache.Message();
        }
        else if (!m_compiled.Valid())
        {
            m_visible.clear();
        }
        SubmitCountIfStale(f, snap);
    }

    void FindBarModel::Apply(Text::SearchJobResult& r, const FindBarFrame& f)
    {
        const Text::RopeSnapshot now = m_buffer.Snapshot();
        switch (r.kind)
        {
        case Text::SearchJobKind::Find:
        {
            if (r.ticket != m_findTicket) return;
            m_findTicket = 0;
            if (r.status != Text::SearchStatus::Complete && !r.message.empty()) m_error = r.message;
            if (!r.found) return;                                    // no match then: not re-asked (D-R4)
            const std::optional<Text::ByteRange> found = ToNow(*r.found, r.snapshot);
            if (!found) { m_request = m_findOrigin; return; }        // its row changed meanwhile (or a log gap): ask again
            SetActive(*found, now);
            Text::TextCommands cmd(m_buffer, *f.selections);
            Text::SearchCommands::SelectRanges(cmd, std::span<const Text::ByteRange>(&*found, 1), found->begin);
            if (m_reveal) m_reveal(*found);
            return;
        }
        case Text::SearchJobKind::Count:
        {
            if (r.ticket != m_countTicket) return;
            m_countTicket = 0;
            AppliedCount c;
            c.snapshot = r.snapshot;
            c.total = r.total;
            c.currentIndex = r.currentIndex;
            c.current = m_countKey.active ? std::optional<Text::ByteOffset>(*m_countKey.active) : std::nullopt;
            c.status = r.status;
            c.buckets = std::move(r.bucketCounts);
            c.approximate = m_compiled.multiline && r.version != now.version;   // a spanning match may have changed (no top-up)
            m_count = std::move(c);
            if (m_compiled.multiline)
            {
                m_visible = std::move(r.visible);
                m_visibleSnap = r.snapshot;
            }
            if (r.status == Text::SearchStatus::TooLargeForMultiline || r.status == Text::SearchStatus::MatchLimitHit) m_error = r.message;
            CarryForward(now);
            return;
        }
        case Text::SearchJobKind::ReplaceAll:
        {
            if (r.ticket != m_replaceAllTicket) return;
            m_replaceAllTicket = 0;
            if (m_readOnly) return;   // never edit a read-only buffer, whatever raced in
            if (r.status != Text::SearchStatus::Complete)
            {
                m_error = r.message.empty() ? std::string("Replace All stopped: the search did not complete.") : r.message;
                return;
            }
            const std::optional<std::span<const Text::EditLogEntry>> edits = Text::EditsSinceCovered(m_buffer, r.version);
            if (!edits) { m_request = Request::ReplaceAll; return; }   // a log gap: collect again
            std::vector<Text::EditOp> ops;
            ops.reserve(r.edits.size());
            std::size_t skipped = 0;
            for (Text::EditOp& e : r.edits)
            {
                const std::optional<Text::ByteRange> moved = edits->empty() ? std::optional<Text::ByteRange>(e.range)
                                                                            : Text::MapRangeForward(e.range, r.snapshot.rope, *edits, m_buffer.Text());
                if (moved) ops.push_back(Text::EditOp{ *moved, std::move(e.text) });
                else ++skipped;
            }
            Text::SearchCommands::ReplaceAll(m_buffer, *f.selections, std::move(ops));   // spec s5.2: one undo step
            m_active.reset();
            if (skipped > 0)
                m_error = std::format("Replace All left {} match{} on lines that changed while it ran.", skipped, skipped == 1 ? "" : "es");
            return;
        }
        case Text::SearchJobKind::Cursors:
        {
            if (r.ticket != m_cursorsTicket) return;
            m_cursorsTicket = 0;
            const std::optional<std::span<const Text::EditLogEntry>> edits = Text::EditsSinceCovered(m_buffer, r.version);
            if (!edits) { m_request = Request::Cursors; return; }      // a log gap: collect again
            std::vector<Text::ByteRange> ranges;
            ranges.reserve(r.edits.size());
            for (const Text::EditOp& e : r.edits)
                if (const std::optional<Text::ByteRange> moved = edits->empty() ? std::optional<Text::ByteRange>(e.range)
                                                                                : Text::MapRangeForward(e.range, r.snapshot.rope, *edits, m_buffer.Text()))
                    ranges.push_back(*moved);
            const bool alreadyConfirmed = std::exchange(m_autoConfirm, false);
            const Text::CursorGate gate = Text::CheckCursorCount(ranges.size(), f.maxCursors);
            if (gate == Text::CursorGate::NeedsConfirmation && !alreadyConfirmed)
            {
                m_pendingCursors = std::move(ranges);
                m_pendingSnap = now;
            }
            else if (gate != Text::CursorGate::Empty)
            {
                Text::TextCommands cmd(m_buffer, *f.selections);
                Text::SearchCommands::SelectRanges(cmd, ranges, f.selections->Primary().head);
            }
            return;
        }
        }
    }

    void FindBarModel::ProcessConfirmation(const FindBarFrame& f)
    {
        const Confirm c = std::exchange(m_confirm, Confirm::None);
        if (c == Confirm::None || m_pendingCursors.empty()) return;
        if (c == Confirm::Yes)
        {
            const std::optional<std::span<const Text::EditLogEntry>> edits = Text::EditsSinceCovered(m_buffer, m_pendingSnap.version);
            if (edits)
            {
                std::vector<Text::ByteRange> ranges;                 // carried to now (D-R4); a touched row drops its cursor
                for (const Text::ByteRange& p : m_pendingCursors)
                    if (const std::optional<Text::ByteRange> moved = edits->empty() ? std::optional<Text::ByteRange>(p)
                                                                                    : Text::MapRangeForward(p, m_pendingSnap.rope, *edits, m_buffer.Text()))
                        ranges.push_back(*moved);
                Text::TextCommands cmd(m_buffer, *f.selections);
                Text::SearchCommands::SelectRanges(cmd, ranges, f.selections->Primary().head);
            }
            else
            {
                m_autoConfirm = true;                                // a log gap: collect again, already confirmed
                m_request = Request::Cursors;
            }
        }
        m_pendingCursors.clear();
    }

    void FindBarModel::SubmitFind(Request origin, const Text::RopeSnapshot& snap, const FindBarFrame& f, Text::ByteOffset from, bool forward,
                                  bool notEmptyAtFrom)
    {
        Text::SearchJob j = Job(Text::SearchJobKind::Find, snap, f);
        j.from = from;
        j.forward = forward;
        j.wrap = true;
        j.notEmptyAtFrom = notEmptyAtFrom;
        m_findOrigin = origin;
        m_findTicket = m_worker.Submit(std::move(j));
    }

    void FindBarModel::ProcessRequest(const FindBarFrame& f)
    {
        const Request req = std::exchange(m_request, Request::None);
        if (req == Request::None || !m_compiled.Valid()) return;
        const Text::RopeSnapshot snap = m_buffer.Snapshot();
        const Text::ByteRange sel = Ordered(f.selections->Primary());
        const std::optional<Text::ByteRange> active = ActiveMatch();
        switch (req)
        {
        case Request::Incremental:
            SubmitFind(req, snap, f, m_searchStart, true);
            break;
        case Request::Next:
            // After an empty match the next one starts AT its end but may not be that empty match again (rev-2 4.6).
            if (active) SubmitFind(req, snap, f, active->end, true, active->begin == active->end);
            else SubmitFind(req, snap, f, sel.end, true);
            break;
        case Request::Previous:
            SubmitFind(req, snap, f, active ? active->begin : sel.begin, false);
            break;
        case Request::Replace:
            if (m_readOnly) break;
            if (active && sel.begin == active->begin && sel.end == active->end)
            {
                std::string text = m_replacement;
                if (m_query.regex)
                    Text::TextSearch::ForEachMatch(snap, m_compiled, { active->begin, active->begin + 1 }, f.limits, nullptr,
                                                   [&](const Text::SearchHit& h)
                    {
                        if (h.range.begin == active->begin && h.range.end == active->end)
                        {
                            text = Text::ExpandReplacement(m_replacement, h, true);
                            return false;
                        }
                        return true;
                    }, nullptr);
                Text::SearchCommands::ReplaceOne(m_buffer, *f.selections, *active, text);
                m_active.reset();
                // Continue after the replacement; an empty match replaced is not found again where it was (rev-2 4.6).
                SubmitFind(Request::Next, m_buffer.Snapshot(), f, active->begin + text.size(), true, active->begin == active->end);
            }
            else
            {
                SubmitFind(Request::Next, snap, f, sel.begin, true);   // select the next match first; the next Replace replaces it
            }
            break;
        case Request::ReplaceAll:
        {
            if (m_readOnly) break;
            Text::SearchJob j = Job(Text::SearchJobKind::ReplaceAll, snap, f);
            j.replacement = m_replacement;
            j.regexReplacement = m_query.regex;
            m_replaceAllTicket = m_worker.Submit(std::move(j));
            break;
        }
        case Request::Cursors:
            m_cursorsTicket = m_worker.Submit(Job(Text::SearchJobKind::Cursors, snap, f));
            break;
        case Request::None:
            break;
        }
    }

    void FindBarModel::SubmitCountIfStale(const FindBarFrame& f, const Text::RopeSnapshot& snap)
    {
        if (!m_compiled.Valid()) return;
        CountKey key;
        key.generation = m_generation;
        if (const std::optional<Text::ByteRange> a = ActiveMatch()) key.active = a->begin;
        key.buckets = f.scrollbarBuckets;
        if (m_compiled.multiline) { key.firstRow = f.firstVisibleRow; key.lastRow = f.lastVisibleRow; }
        // The question: the query, the active match, the histogram height. A new version or a scroll
        // is not a new question.
        const bool sameQuestion = key.generation == m_countKey.generation && key.active == m_countKey.active
                               && key.buckets == m_countKey.buckets;
        // D-R4: a count in flight is never replaced because the version moved (or a Follow view
        // scrolled) -- that starved the count on a log under Follow. It is carried forward when it lands.
        if (m_countTicket != 0 && sameQuestion) return;
        if (m_countTicket == 0 && key == m_countKey && m_count && m_count->snapshot.version == snap.version) return;   // answered
        m_countKey = key;
        Text::SearchJob j = Job(Text::SearchJobKind::Count, snap, f);
        j.hasCurrent = key.active.has_value();
        j.current = key.active.value_or(0);
        j.buckets = f.scrollbarBuckets;
        j.wantVisible = m_compiled.multiline;
        j.visibleFirstRow = f.firstVisibleRow;
        j.visibleLastRow = f.lastVisibleRow;
        // The same question for a newer version: count only the rows the log touched (TE4-8's top-up),
        // when the last count was complete, the query is single-line and the log reaches back.
        if (m_countTicket == 0 && sameQuestion && m_count && !m_compiled.multiline && m_count->status == Text::SearchStatus::Complete
            && m_count->buckets.size() == f.scrollbarBuckets)
        {
            const std::optional<std::span<const Text::EditLogEntry>> edits = Text::EditsSinceCovered(m_buffer, m_count->snapshot.version);
            const std::optional<Text::EditedRows> span = edits ? Text::EditedRowSpan(*edits, m_count->snapshot.rope.LineCount())
                                                               : std::nullopt;
            if (span)
            {
                j.topUp = true;
                j.base = m_count->snapshot;
                j.baseFirstRow = span->first;
                j.baseLastRow = span->lastBefore;
                j.firstRow = span->first;
                j.lastRow = span->lastAfter;
                j.baseTotal = m_count->total;
                j.baseBuckets = m_count->buckets;
                j.baseCurrentIndex = m_activeIndex;                  // CarryForward checked it indexes this active match
            }
        }
        if (!j.topUp && m_count && m_compiled.multiline && m_count->snapshot.version != snap.version) m_count->approximate = true;
        m_countTicket = m_worker.Submit(std::move(j));
    }
}
