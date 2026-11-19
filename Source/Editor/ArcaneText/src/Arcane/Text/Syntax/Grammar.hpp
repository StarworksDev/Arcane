#pragma once

// .arcsyntax grammars (spec s4.1). ParseGrammar turns the JSON into a
// GrammarDesc and validates its shape strictly (unknown keys are errors, so a
// typo becomes a Problems row naming the rule instead of a silently dead
// rule). Regexes are compiled later, by CompileGrammarRules (TE3-8).

#include <Arcane/Modules/ArcaneTextApi.hpp>
#include <Arcane/Text/Syntax/Regex.hpp>
#include <Arcane/Text/Syntax/Scope.hpp>
#include <Arcane/Text/Syntax/SyntaxTypes.hpp>

#include <Arcane/Base/Assert.hpp>
#include <Arcane/Core/Constant.hpp>

#include <cstdint>
#include <expected>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace Arcane::Text
{
    ARC_CONSTANT("file format: the .arcsyntax version this editor reads (spec s4.1)")
    inline constexpr int kArcSyntaxVersion = 1;

    struct RuleDesc
    {
        enum class Kind : std::uint8_t { Match, Region };
        Kind kind = Kind::Match;
        std::string path;           // "patterns[3].patterns[0]": names the rule in Problems rows
        std::string match;          // Match
        std::string begin;          // Region
        std::string end;            // Region (required)
        std::string escape;         // Region (optional)
        std::string scope;          // both (optional)
        std::string contentScope;   // Region (optional)
        std::string embed;          // Region: another grammar's name for the content (exclusive with patterns)
        std::vector<std::pair<std::uint32_t, std::string>> captures;            // Match: group -> scope, ascending
        std::vector<std::pair<std::string, std::vector<std::string>>> keywords; // Match: scope -> words
        std::vector<RuleDesc> patterns;                                         // Region: nested rules
    };

    struct SymbolDesc
    {
        std::string match;
        std::uint32_t nameGroup = 0;
        std::string kind;
    };

    struct GrammarDesc
    {
        std::string name;
        std::string scope;
        std::string notice;                      // attribution of ported content; not used by the engine
        std::vector<std::string> files;          // lowercase: an extension ".json" or a whole file name ".bashrc"
        std::string firstLine;
        std::string lineComment;
        std::string blockCommentBegin;
        std::string blockCommentEnd;
        std::vector<std::pair<char, char>> brackets;
        std::vector<std::pair<std::string, std::string>> autoClose;
        std::string indentIncrease;
        std::string indentDecrease;
        std::string wordChars = "A-Za-z0-9_";    // a regex character-class body (vim's iskeyword, s6.5)
        std::vector<SymbolDesc> symbols;
        std::string foldBegin;
        std::string foldEnd;
        bool lineLocal = false;
        std::vector<RuleDesc> patterns;
    };

    struct GrammarError
    {
        std::string rulePath;   // "" = the file's top level
        std::string message;
        [[nodiscard]] std::string Text() const { return rulePath.empty() ? message : rulePath + ": " + message; }
    };

    [[nodiscard]] ARC_TEXT_API std::expected<GrammarDesc, GrammarError> ParseGrammar(std::string_view jsonText);
    [[nodiscard]] ARC_TEXT_API bool IsValidScopeName(std::string_view scope) noexcept;

    struct ScopeRef
    {
        ScopeId id = 0;
        std::uint8_t flags = kRunNone;   // RunFlagsForScopeName of the scope's name
    };

    struct CompiledRule
    {
        RuleDesc::Kind kind = RuleDesc::Kind::Match;
        std::string path;
        std::shared_ptr<const Regex> match;     // Match: the token; Region: begin
        std::shared_ptr<const Regex> end;       // Region
        std::shared_ptr<const Regex> escape;    // Region, optional
        ScopeRef scope;                         // Match token / Region delimiters (id 0 = none: the surrounding content scope)
        ScopeRef contentScope;                  // Region content (id 0 = use `scope`)
        std::uint8_t contentFlags = kRunNone;   // flags of the region's content: contentScope's, else scope's
        std::vector<std::pair<std::uint32_t, ScopeRef>> captures;
        std::unordered_map<std::string, ScopeRef, TransparentStringHash, std::equal_to<>> keywords;
        std::vector<std::uint32_t> children;    // Region: nested rule indices
        std::int32_t embed = -1;                // Region: index into EmbedNames() / CompiledGrammar::Embed()
    };

    struct CompiledSymbol
    {
        std::shared_ptr<const Regex> regex;
        std::uint32_t nameGroup = 0;
        std::string kind;
    };

    // What CompileGrammarRules builds; frozen into a GrammarRules.
    struct GrammarRulesData
    {
        GrammarDesc desc;
        ScopeId rootScope = 0;
        std::vector<CompiledRule> rules;
        std::vector<std::uint32_t> root;
        std::vector<std::string> embedNames;
        std::shared_ptr<const Regex> firstLine, foldBegin, foldEnd, indentIncrease, indentDecrease, wordClass;
        std::vector<CompiledSymbol> symbols;
    };

    // Immutable after CompileGrammarRules; shared read-only by every thread and
    // every relink.
    class GrammarRules
    {
    public:
        explicit GrammarRules(GrammarRulesData data) : m(std::move(data)) {}

        [[nodiscard]] const std::string& Name() const noexcept { return m.desc.name; }
        [[nodiscard]] const GrammarDesc& Desc() const noexcept { return m.desc; }
        [[nodiscard]] ScopeId RootScope() const noexcept { return m.rootScope; }
        [[nodiscard]] bool LineLocal() const noexcept { return m.desc.lineLocal; }
        [[nodiscard]] const std::vector<std::uint32_t>& RootRules() const noexcept { return m.root; }
        [[nodiscard]] const CompiledRule& Rule(std::uint32_t index) const { return m.rules[index]; }
        [[nodiscard]] std::size_t RuleCount() const noexcept { return m.rules.size(); }
        [[nodiscard]] const std::vector<std::string>& EmbedNames() const noexcept { return m.embedNames; }
        [[nodiscard]] const std::shared_ptr<const Regex>& FirstLine() const noexcept { return m.firstLine; }
        [[nodiscard]] const std::shared_ptr<const Regex>& FoldBegin() const noexcept { return m.foldBegin; }
        [[nodiscard]] const std::shared_ptr<const Regex>& FoldEnd() const noexcept { return m.foldEnd; }
        [[nodiscard]] const std::shared_ptr<const Regex>& IndentIncrease() const noexcept { return m.indentIncrease; }
        [[nodiscard]] const std::shared_ptr<const Regex>& IndentDecrease() const noexcept { return m.indentDecrease; }
        [[nodiscard]] const std::shared_ptr<const Regex>& WordClass() const noexcept { return m.wordClass; }   // "[" + wordChars + "]"
        [[nodiscard]] const std::vector<CompiledSymbol>& Symbols() const noexcept { return m.symbols; }
        [[nodiscard]] const std::vector<std::pair<char, char>>& Brackets() const noexcept { return m.desc.brackets; }

    private:
        GrammarRulesData m;
    };

    // One linking of a GrammarRules to the snapshots of the grammars it embeds
    // (spec s4.1): immutable, refcounted, versioned. Holding a snapshot keeps
    // its rules, its regexes and its embedded grammars alive -- a reload never
    // pulls compiled patterns out from under the highlight worker.
    class CompiledGrammar
    {
    public:
        CompiledGrammar(std::shared_ptr<const GrammarRules> rules, std::vector<GrammarSnapshot> embeds, std::uint64_t version)
            : m_rules(std::move(rules)), m_embeds(std::move(embeds)), m_version(version) {}

        [[nodiscard]] std::uint64_t grammarVersion() const noexcept { return m_version; }   // skeleton spelling
        [[nodiscard]] const GrammarRules& Rules() const noexcept { return *m_rules; }
        [[nodiscard]] const std::shared_ptr<const GrammarRules>& RulesPtr() const noexcept { return m_rules; }
        // `index` is a CompiledRule::embed, where -1 means "no embed": callers
        // test embed >= 0 first. An out-of-range index is a caller bug; it is
        // reported (ARC_ENSURE, once per call site) and answered as an
        // unresolved embed instead of reading past the vector. The ARC_ENSURE
        // below is ONE latched site: TokenizerTest's "CompiledGrammar::Embed: an
        // out-of-range index is unresolved..." case is its only test caller, so a
        // new out-of-range test elsewhere would silence that case's report.
        [[nodiscard]] const GrammarSnapshot& Embed(std::int32_t index) const
        {
            static const GrammarSnapshot unresolved;
            if (!ARC_ENSURE(index >= 0 && static_cast<std::size_t>(index) < m_embeds.size(),
                            "CompiledGrammar::Embed: index out of range (test CompiledRule::embed >= 0 first)"))
                return unresolved;
            return m_embeds[static_cast<std::size_t>(index)];
        }
        [[nodiscard]] const std::vector<GrammarSnapshot>& Embeds() const noexcept { return m_embeds; }
        [[nodiscard]] const std::string& Name() const noexcept { return m_rules->Name(); }
        [[nodiscard]] bool LineLocal() const noexcept { return m_rules->LineLocal(); }

    private:
        std::shared_ptr<const GrammarRules> m_rules;
        std::vector<GrammarSnapshot> m_embeds;   // parallel to Rules().EmbedNames(); nullptr = unresolved (content draws in contentScope)
        std::uint64_t m_version = 0;
    };

    [[nodiscard]] ARC_TEXT_API std::expected<std::shared_ptr<const GrammarRules>, GrammarError> CompileGrammarRules(GrammarDesc desc, ScopeTable& scopes);
    // `embeds` must be parallel to rules->EmbedNames(): a shorter vector is
    // padded with nullptr (unresolved); a longer one is reported and truncated.
    [[nodiscard]] ARC_TEXT_API GrammarSnapshot LinkGrammar(std::shared_ptr<const GrammarRules> rules, std::vector<GrammarSnapshot> embeds,
                                                           std::uint64_t version);
    // The built-in fallback (spec s4.1): "Plain Text", text.plain, line-local, no rules.
    [[nodiscard]] ARC_TEXT_API GrammarSnapshot MakePlainTextGrammar(ScopeTable& scopes, std::uint64_t version);
}
