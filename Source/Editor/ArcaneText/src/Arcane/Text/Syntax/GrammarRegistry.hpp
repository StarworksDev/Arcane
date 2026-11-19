#pragma once

// The grammar registry (spec s4.1): search path, name overrides, validation
// with Problems rows, refcounted versioned snapshots, detection, live reload.
//
// Threads: the writers (SetSearchDirs, SetProblemSink, Register/Unregister,
// Reload, NotifySaved, PollChanges, PumpProblems) belong to the UI thread.
// The readers (Find, PlainText, Detect, Names, Generation) may be called from
// any thread: Reload builds the whole name -> snapshot table off to the side
// and publishes it with one pointer swap under a mutex, so a reader sees
// either the table before a reload or the one after it, never a mix.
// RegexLimitHit may be called from any thread (the highlight worker).

#include <Arcane/Modules/ArcaneTextApi.hpp>
#include <Arcane/Text/Syntax/Grammar.hpp>
#include <Arcane/Text/Syntax/LanguageOverrides.hpp>
#include <Arcane/Text/Syntax/Regex.hpp>
#include <Arcane/Text/Syntax/Scope.hpp>
#include <Arcane/Text/Syntax/Tokenizer.hpp>

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <tuple>
#include <unordered_map>
#include <vector>

namespace Arcane::Text
{
    enum class GrammarOrigin : std::uint8_t { Engine, Project, Plugin };

    struct GrammarSearchDir
    {
        std::filesystem::path dir;
        GrammarOrigin origin = GrammarOrigin::Engine;
    };

    struct GrammarProblem
    {
        enum class Kind : std::uint8_t { Invalid, EmbedMissing, RegexLimit };
        Kind kind = Kind::Invalid;
        std::string source;     // the file (generic path) or "plugin:<owner>/<label>"
        std::string grammar;    // the grammar's name when known
        std::string rulePath;   // "patterns[2].end"; "" = the file's top level
        std::string message;
    };

    // Publication-group semantics (Arcane::Diagnostics): each call REPLACES the
    // key's rows; an empty span retracts them.
    using GrammarProblemSink = std::function<void(std::string_view key, std::span<const GrammarProblem> problems)>;

    class ARC_TEXT_API GrammarRegistry final : public ISyntaxProblemSink
    {
    public:
        GrammarRegistry();
        ~GrammarRegistry() override;
        GrammarRegistry(const GrammarRegistry&)            = delete;
        GrammarRegistry& operator=(const GrammarRegistry&) = delete;

        [[nodiscard]] ScopeTable& Scopes() noexcept { return m_scopes; }
        [[nodiscard]] const ScopeTable& Scopes() const noexcept { return m_scopes; }

        void SetSearchDirs(std::vector<GrammarSearchDir> dirs);   // priority order; call Reload() after
        void SetProblemSink(GrammarProblemSink sink);
        void RegisterPluginGrammar(std::string owner, std::string label, std::string jsonText);
        void UnregisterPluginGrammars(std::string_view owner);

        void Reload();
        bool NotifySaved(const std::filesystem::path& file);
        bool PollChanges();

        // Readers: any thread (see the file comment).
        [[nodiscard]] GrammarSnapshot Find(std::string_view name) const;
        [[nodiscard]] GrammarSnapshot PlainText() const;
        [[nodiscard]] GrammarSnapshot Detect(const std::filesystem::path& file, std::string_view firstLine,
                                             std::span<const LanguageOverride> overrides) const;
        [[nodiscard]] std::vector<std::string> Names() const;
        // Stored after the table it counts is published: a reader that sees
        // generation G and then calls Find gets a table at least as new as G.
        [[nodiscard]] std::uint64_t Generation() const noexcept { return m_generation.load(std::memory_order_acquire); }

        void RegexLimitHit(const CompiledGrammar& grammar, std::uint32_t ruleIndex, std::string_view which) override;
        void PumpProblems();

    private:
        struct Source
        {
            std::string label;   // problem source / key suffix
            std::filesystem::path path;
            std::string text;
        };
        // What a grammar claims for detection. A grammar that fails to compile
        // keeps its claim (spec s4.1) so a lower-priority grammar cannot take
        // its files and hide the breakage; it resolves to Plain Text.
        struct Claim
        {
            std::vector<std::string> files;
            std::string firstLineText;
            std::shared_ptr<const Regex> firstLine;
            [[nodiscard]] bool SameAs(const Claim& o) const { return files == o.files && firstLineText == o.firstLineText; }
        };
        struct Entry
        {
            std::shared_ptr<const GrammarRules> rules;   // nullptr = named but invalid -> Plain Text
            std::size_t sourceIndex = 0;
            Claim claim;
        };
        struct PluginText
        {
            std::string owner, label, text;
        };
        using Signature = std::vector<std::tuple<std::string, std::uintmax_t, std::int64_t>>;

        // One published state of the registry: immutable once published,
        // swapped whole by Reload (the atomic publish the readers rely on).
        struct Table
        {
            std::map<std::string, GrammarSnapshot, std::less<>> grammars;   // by name (Plain Text included)
            std::vector<std::string> priority;   // names, lowest priority first (source order of the winning entry)
            std::map<std::string, Claim, std::less<>> claims;   // detection claims by name (broken grammars included)
            GrammarSnapshot plain;
        };

        struct LimitRow
        {
            std::uint64_t grammarVersion = 0;   // the snapshot the hit was reported against
            GrammarProblem problem;
        };

        [[nodiscard]] std::shared_ptr<const Table> Acquire() const;
        [[nodiscard]] std::vector<Source> GatherSources() const;
        [[nodiscard]] Signature ScanSignature() const;
        void Publish(std::map<std::string, std::vector<GrammarProblem>> problems);
        [[nodiscard]] bool IsCurrent(const std::string& name, std::uint64_t grammarVersion) const;
        void PublishLimitRows(const std::string& name);
        void RetireStaleLimitRows();   // after Reload: drop rows (and once-only keys) of replaced versions

        ScopeTable m_scopes;
        std::vector<GrammarSearchDir> m_dirs;
        std::vector<PluginText> m_pluginTexts;
        GrammarProblemSink m_sink;
        GrammarSnapshot m_builtinPlain;   // MakePlainTextGrammar, used when no valid "Plain Text" file exists
        std::unordered_map<std::string, std::shared_ptr<const GrammarRules>> m_rulesByText;   // compile cache, keyed by source text
        std::set<std::string> m_publishedKeys;
        Signature m_signature;
        std::uint64_t m_nextVersion = 1;

        mutable std::mutex m_tableMutex;       // guards the m_table pointer only (not the Table it points at)
        std::shared_ptr<const Table> m_table;  // never null after construction
        std::atomic<std::uint64_t> m_generation{ 0 };

        std::mutex m_limitMutex;
        std::set<std::tuple<std::uint64_t, std::uint32_t, std::string>> m_limitSeen;
        std::vector<LimitRow> m_limitQueue;
        std::map<std::string, std::vector<LimitRow>> m_limitRows;   // by grammar name, UI thread; current versions only
    };
}
