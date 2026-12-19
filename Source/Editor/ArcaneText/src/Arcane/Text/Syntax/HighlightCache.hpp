#pragma once

// The per-buffer highlight cache (spec s4.4). UI-thread owned; the worker
// never touches it -- its results arrive through a queue (TE3-16). See the
// TE3-14 task text for the checkpoint model.

#include <Arcane/Modules/ArcaneTextApi.hpp>
#include <Arcane/Text/Core/Rope.hpp>
#include <Arcane/Text/Core/TextBuffer.hpp>
#include <Arcane/Text/Syntax/GapVector.hpp>
#include <Arcane/Text/Syntax/Grammar.hpp>
#include <Arcane/Text/Syntax/HighlightWorker.hpp>
#include <Arcane/Text/Syntax/StateTable.hpp>
#include <Arcane/Text/Syntax/SyntaxLimits.hpp>
#include <Arcane/Text/Syntax/SyntaxTypes.hpp>
#include <Arcane/Text/Syntax/Tokenizer.hpp>

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <unordered_map>
#include <vector>

namespace Arcane::Text
{
    // What the cache reads from a buffer. TextBuffer is adapted by
    // BufferHighlightText; tests use a deterministic fake.
    class ARC_TEXT_API IHighlightText
    {
    public:
        virtual ~IHighlightText() = default;
        [[nodiscard]] virtual std::uint64_t Version() const = 0;
        [[nodiscard]] virtual RopeSnapshot Snapshot() const = 0;
        [[nodiscard]] virtual std::span<const EditLogEntry> EditsSince(std::uint64_t version) const = 0;
        // False when the log no longer reaches back to `version` (TE1 keeps the newest 4096 batches): invalidate everything.
        [[nodiscard]] virtual bool EditLogCovers(std::uint64_t version) const = 0;
    };

    class BufferHighlightText final : public IHighlightText
    {
    public:
        explicit BufferHighlightText(const TextBuffer& buffer) : m_buffer(buffer) {}
        [[nodiscard]] std::uint64_t Version() const override { return m_buffer.Version(); }
        [[nodiscard]] RopeSnapshot Snapshot() const override { return m_buffer.Snapshot(); }
        [[nodiscard]] std::span<const EditLogEntry> EditsSince(std::uint64_t version) const override { return m_buffer.EditsSince(version); }
        [[nodiscard]] bool EditLogCovers(std::uint64_t version) const override { return m_buffer.EditLogCovers(version); }

    private:
        const TextBuffer& m_buffer;
    };

    // A row in version-v coordinates -> the same row now, or nullopt when an
    // edit in `edits` (all newer than v, oldest first) replaced it.
    [[nodiscard]] ARC_TEXT_API std::optional<std::uint32_t> MapRowForward(std::uint32_t row, std::span<const EditLogEntry> edits) noexcept;

    struct HighlightStats
    {
        std::uint32_t syncLinesThisFrame = 0;   // lines the UI thread tokenized this frame
        std::uint64_t syncUsThisFrame = 0;      // wall time the UI thread spent catching up this frame
        std::uint64_t resultsApplied = 0;
        std::uint64_t resultsDiscarded = 0;
        std::uint64_t rowsFromWorker = 0;
        std::uint64_t jobsSubmitted = 0;
        std::uint64_t resets = 0;
    };

    class ARC_TEXT_API HighlightCache
    {
    public:
        struct Services
        {
            MatchScratch* uiScratch = nullptr;              // the UI thread's PCRE2 state (required, spec s4.2)
            IHighlightExecutor* executor = nullptr;         // the worker (TE3-16); nullptr = UI catch-up only
            ISyntaxProblemSink* problems = nullptr;         // regex-limit reports; called on the UI thread only (the worker's
                                                            // reports are forwarded when its result is applied)
            std::function<std::uint64_t()> clock;           // microseconds; empty = SteadyNowUs
        };

        HighlightCache(const IHighlightText& text, GrammarSnapshot grammar, Services services, SyntaxLimits limits);
        ~HighlightCache();
        HighlightCache(const HighlightCache&)            = delete;
        HighlightCache& operator=(const HighlightCache&) = delete;

        void SetGrammar(GrammarSnapshot grammar);
        void SetLimits(const SyntaxLimits& limits);
        [[nodiscard]] const GrammarSnapshot& Grammar() const noexcept { return m_grammar; }

        // Once per frame, before any Line(): syncs the buffer's edits, drops
        // settled checkpoints, resets the frame's catch-up allowance.
        void BeginFrame(std::uint32_t firstVisibleRow, std::uint32_t lastVisibleRow);

        // Binding (plan skeleton): the row's tokens, or nullptr when not ready
        // (draw plain). Never tokenizes beyond the catch-up bounds.
        const LineTokens* Line(std::uint32_t row);
        // The row's tokens if they are ready now; never does any work.
        [[nodiscard]] const LineTokens* Peek(std::uint32_t row) const;

        [[nodiscard]] bool Enabled() const noexcept { return m_mode != Mode::Disabled; }
        [[nodiscard]] std::uint32_t Frontier() const noexcept;
        [[nodiscard]] std::uint32_t RowCount() const noexcept { return m_snapshot.rope.LineCount(); }
        [[nodiscard]] std::uint64_t ContentGeneration() const noexcept { return m_contentGeneration; }
        [[nodiscard]] HighlightStats Stats() const noexcept;
        [[nodiscard]] std::uint64_t SyncedVersion() const noexcept { return m_syncedVersion; }

    private:
        enum class Mode : std::uint8_t { Stateful, LineLocal, Disabled };
        enum class StepResult : std::uint8_t { Nothing, Resolved, Tokenized };

        struct HighlightRow
        {
            bool hasTokens = false;
            StateId startState = StateTable::kRoot;
            LineTokens tokens;
        };
        struct LocalRow
        {
            LineTokens tokens;
            std::uint64_t frame = 0;
        };

        [[nodiscard]] Mode ModeFor() const;
        void Reset();
        void Sync();
        void ApplyEdit(const EditLogEntry& e);
        void ApplyEditLocal(const EditLogEntry& e);
        void ResolveFree();
        void DrainResults();
        void ApplyResult(HighlightResult& result);
        void Schedule();
        StepResult Step(std::uint32_t budgetUs);
        const LineTokens* LocalLine(std::uint32_t row);
        void EvictLocal();
        void AddCheckpoint(std::uint32_t row);
        void EraseCheckpoint(std::uint32_t row);
        [[nodiscard]] TokenizeOptions Options(std::uint32_t budgetUs) const;
        [[nodiscard]] std::uint64_t Now() const;

        const IHighlightText& m_text;
        // Declaration order is load-bearing: m_tokenizer and m_states die before m_grammar, whose rules their
        // StateFrame::grammar pointers point into.
        GrammarSnapshot m_grammar;
        Services m_services;
        SyntaxLimits m_limits;
        Mode m_mode = Mode::Disabled;
        std::shared_ptr<StateTable> m_states;
        std::optional<Tokenizer> m_tokenizer;
        RopeSnapshot m_snapshot;
        std::uint64_t m_syncedVersion = 0;
        std::uint64_t m_epoch = 0;   // bumped by every Reset(): StateIds of another epoch mean nothing here
        GapVector<HighlightRow> m_rows;
        std::vector<std::uint32_t> m_checkpoints;   // sorted, unique
        std::unordered_map<std::uint32_t, LocalRow> m_local;
        std::uint64_t m_frame = 0;
        std::uint32_t m_firstVisible = 0;
        std::uint32_t m_lastVisible = 0;
        std::uint32_t m_frameLines = 0;
        std::uint64_t m_frameUs = 0;
        bool m_wantUrgent = false;        // this frame: a visible row was refused (TE3-16 raises the worker's priority)
        bool m_urgentLastFrame = false;
        std::uint64_t m_contentGeneration = 0;
        HighlightStats m_stats;
        std::string m_line;
        std::shared_ptr<HighlightResultQueue> m_results = std::make_shared<HighlightResultQueue>();
        bool m_inFlight = false;          // one job per cache; Reset() keeps it (the old epoch's job holds the slot)
        std::uint64_t m_ticket = 0;
        std::uint32_t m_lastJobRows = 0;
    };
}
