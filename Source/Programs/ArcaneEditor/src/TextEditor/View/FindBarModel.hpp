#pragma once

// The find bar's state machine (text editor spec s5.2; TE4-10). No ImGui
// (FindBar.cpp draws it). Counting, finding and collecting run on its own
// SearchWorker against snapshots; the visible rows' matches come from a
// VisibleMatchCache recomputed per snapshot. A worker result computed on an older
// version is carried to the current one through the edit log (D-R4,
// SearchForward.hpp); the count is kept and topped up over the rows the log
// touched. Commands are REQUESTS the next Update() runs, so every selection change
// happens inside Update with that frame's view, through TextCommands (spec s2.1).

#include <Arcane/Text/Core/Anchor.hpp>
#include <Arcane/Text/Core/SearchCommands.hpp>
#include <Arcane/Text/Core/SearchWorker.hpp>
#include <Arcane/Text/Core/Selection.hpp>
#include <Arcane/Text/Core/TextBuffer.hpp>

#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace Arcane::Editor
{
    struct FindBarFrame
    {
        Text::SelectionSet* selections = nullptr;   // the focused view's (TE4-17)
        std::string_view wordChars;                 // the grammar's (whole word)
        Text::SearchLimits limits;                  // SearchLimitsFromSettings (TE4-11)
        std::uint32_t firstVisibleRow = 0, lastVisibleRow = 0;   // buffer rows
        std::uint32_t scrollbarBuckets = 0;         // the scrollbar track's height in pixels (TE4-16)
        std::uint32_t maxCursors = 0;               // editor.text.maxCursors
    };

    class FindBarModel
    {
    public:
        explicit FindBarModel(Text::TextBuffer& buffer);
        ~FindBarModel();
        FindBarModel(const FindBarModel&) = delete;
        FindBarModel& operator=(const FindBarModel&) = delete;

        // Seeds the query from a single-line primary selection; a multi-line one turns on
        // in-selection instead. Type-to-search starts from the selection's start.
        void Open(bool replace, const Text::SelectionSet& sels);
        void Open(std::string query, bool replace);   // TE6 (and spec 2) open the bar on a given query
        void Close();
        [[nodiscard]] bool IsOpen() const noexcept { return m_open; }
        [[nodiscard]] bool ReplaceMode() const noexcept { return m_replaceMode; }
        void SetReplaceMode(bool on) noexcept { m_replaceMode = on && !m_readOnly; }
        // A read-only (or LOCKED) document: the replace row closes and Replace / Replace All do nothing.
        [[nodiscard]] bool ReadOnly() const noexcept { return m_readOnly; }
        void SetReadOnly(bool on);

        [[nodiscard]] const std::string& QueryText() const noexcept { return m_query.text; }
        void SetQueryText(std::string text);
        [[nodiscard]] const std::string& ReplaceText() const noexcept { return m_replacement; }
        void SetReplaceText(std::string text) { m_replacement = std::move(text); }
        [[nodiscard]] bool Regex() const noexcept { return m_query.regex; }
        void SetRegex(bool on);
        [[nodiscard]] bool CaseSensitive() const noexcept { return m_query.caseSensitive; }
        void SetCaseSensitive(bool on);
        [[nodiscard]] bool WholeWord() const noexcept { return m_query.wholeWord; }
        void SetWholeWord(bool on);
        [[nodiscard]] bool InSelection() const noexcept { return m_inSelection; }
        void SetInSelection(bool on, const Text::SelectionSet& sels);

        void Update(const FindBarFrame& frame);   // once per frame while open (UI thread)

        void Next()               { m_request = Request::Next; }
        void Previous()           { m_request = Request::Previous; }
        void Replace()            { m_request = Request::Replace; }
        void ReplaceAll()         { m_request = Request::ReplaceAll; }
        void SelectAllAsCursors() { m_request = Request::Cursors; }   // spec s5.2: Alt+Enter
        [[nodiscard]] bool PendingCursorConfirmation() const noexcept { return !m_pendingCursors.empty(); }
        [[nodiscard]] std::uint64_t PendingCursorCount() const noexcept { return m_pendingCursors.size(); }
        void ConfirmCursors(bool create) { m_confirm = create ? Confirm::Yes : Confirm::No; }

        [[nodiscard]] std::span<const Text::ByteRange> VisibleMatches() const noexcept { return m_visible; }
        [[nodiscard]] std::optional<Text::ByteRange> ActiveMatch() const noexcept;
        [[nodiscard]] std::string CountText() const;                      // "3 of 17", "17 results", "No results", "...", "~17 results"
        [[nodiscard]] const std::string& ErrorText() const noexcept { return m_error; }
        [[nodiscard]] std::span<const std::uint32_t> Buckets() const noexcept;
        [[nodiscard]] std::uint64_t Generation() const noexcept { return m_generation; }
        void SetRevealHandler(std::function<void(Text::ByteRange)> fn) { m_reveal = std::move(fn); }   // unfold + scroll (TE4-24)
        [[nodiscard]] Text::SearchWorker& Worker() noexcept { return m_worker; }

    private:
        enum class Request : std::uint8_t { None, Incremental, Next, Previous, Replace, ReplaceAll, Cursors };
        enum class Confirm : std::uint8_t { None, Yes, No };
        // The question a count answers. A new VERSION is not a new question: the last count is
        // carried and topped up (D-R4); only these replace a count in flight.
        struct CountKey
        {
            std::uint64_t generation = 0;
            std::optional<Text::ByteOffset> active;
            std::uint32_t buckets = 0, firstRow = 0, lastRow = 0;
            bool operator==(const CountKey&) const = default;
        };
        // The count shown: the last result that applied, for the version it was computed at.
        struct AppliedCount
        {
            Text::RopeSnapshot snapshot;
            std::uint64_t total = 0;
            std::uint64_t currentIndex = 0;                 // 1-based index of `current` (0 = none)
            std::optional<Text::ByteOffset> current;        // the active match it indexed, in snapshot's coordinates
            Text::SearchStatus status = Text::SearchStatus::Complete;
            std::vector<std::uint32_t> buckets;
            bool approximate = false;                       // a multi-line count carried across edits
        };

        Text::SearchJob Job(Text::SearchJobKind kind, const Text::RopeSnapshot& snap, const FindBarFrame& f) const;
        void Recompile(const FindBarFrame& f, const Text::RopeSnapshot& snap);
        // `range` of `from` in the buffer's current coordinates (D-R4); nullopt = dropped or a log gap.
        [[nodiscard]] std::optional<Text::ByteRange> ToNow(Text::ByteRange range, const Text::RopeSnapshot& from) const;
        void CarryForward(const Text::RopeSnapshot& now);
        void Apply(Text::SearchJobResult& r, const FindBarFrame& f);
        void ProcessConfirmation(const FindBarFrame& f);
        void ProcessRequest(const FindBarFrame& f);
        void SubmitFind(Request origin, const Text::RopeSnapshot& snap, const FindBarFrame& f, Text::ByteOffset from, bool forward,
                        bool notEmptyAtFrom = false);
        void SubmitCountIfStale(const FindBarFrame& f, const Text::RopeSnapshot& snap);
        void SetActive(Text::ByteRange r, const Text::RopeSnapshot& now);

        Text::TextBuffer& m_buffer;
        Text::SearchWorker m_worker;
        Text::VisibleMatchCache m_cache;
        Text::AnchorSet m_scope;                       // in-selection ranges, as anchors
        std::vector<std::pair<Text::AnchorSet::Id, Text::AnchorSet::Id>> m_scopeIds;   // (begin, end) per range
        Text::SearchQuery m_query;
        std::string m_replacement;
        Text::CompiledQuery m_compiled;
        std::string m_error;
        bool m_readOnly = false, m_open = false, m_replaceMode = false, m_inSelection = false, m_dirty = false, m_autoConfirm = false;
        std::uint64_t m_generation = 0, m_scopeVersion = 0;
        Text::ByteOffset m_searchStart = 0;
        std::vector<Text::ByteRange> m_visible;
        Text::RopeSnapshot m_visibleSnap;              // multi-line: the version m_visible is in
        std::optional<Text::ByteRange> m_active;
        Text::RopeSnapshot m_activeSnap;               // the version m_active is in
        std::optional<AppliedCount> m_count;
        std::uint64_t m_activeIndex = 0;               // m_count's index of the CURRENT active match (0 = unknown)
        CountKey m_countKey;
        std::uint64_t m_countTicket = 0, m_findTicket = 0, m_replaceAllTicket = 0, m_cursorsTicket = 0;
        Request m_findOrigin = Request::None;
        Request m_request = Request::None;
        Confirm m_confirm = Confirm::None;
        std::vector<Text::ByteRange> m_pendingCursors;
        Text::RopeSnapshot m_pendingSnap;              // the version m_pendingCursors are in
        std::function<void(Text::ByteRange)> m_reveal;
    };
}
