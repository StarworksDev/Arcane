#pragma once

// .arcsyntax grammars (spec s4.1). ParseGrammar turns the JSON into a
// GrammarDesc and validates its shape strictly (unknown keys are errors, so a
// typo becomes a Problems row naming the rule instead of a silently dead
// rule). Regexes are compiled later, by CompileGrammarRules (TE3-8).

#include <Arcane/Modules/ArcaneTextApi.hpp>
#include <Arcane/Text/Syntax/SyntaxTypes.hpp>

#include <Arcane/Core/Constant.hpp>

#include <cstdint>
#include <expected>
#include <string>
#include <string_view>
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
}
