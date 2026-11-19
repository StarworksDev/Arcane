#pragma once

// Inline grammars for the syntax-engine tests, and a compact run printer:
// "0:entity.name.key.t 5:punctuation.t 6:" (byteStart:scope, scope 0 empty).

#include <Arcane/Text/Syntax/Grammar.hpp>
#include <Arcane/Text/Syntax/Scope.hpp>

#include <catch2/catch_test_macros.hpp>

#include <string>
#include <string_view>
#include <vector>

namespace Arcane::Test
{
    inline Arcane::Text::GrammarSnapshot CompileTestGrammar(std::string_view json, Arcane::Text::ScopeTable& scopes,
                                                            std::uint64_t version = 1,
                                                            std::vector<Arcane::Text::GrammarSnapshot> embeds = {})
    {
        auto desc = Arcane::Text::ParseGrammar(json);
        INFO((desc ? std::string() : desc.error().Text()));
        REQUIRE(desc.has_value());
        auto rules = Arcane::Text::CompileGrammarRules(std::move(*desc), scopes);
        INFO((rules ? std::string() : rules.error().Text()));
        REQUIRE(rules.has_value());
        return Arcane::Text::LinkGrammar(std::move(*rules), std::move(embeds), version);
    }

    inline std::string DescribeRuns(const Arcane::Text::LineTokens& t, const Arcane::Text::ScopeTable& scopes)
    {
        std::string out;
        for (const Arcane::Text::TokenRun& r : t.runs)
        {
            if (!out.empty()) out += ' ';
            out += std::to_string(r.byteStart) + ':' + scopes.Name(r.scope);
        }
        return out;
    }

    // A small stateful grammar: line comments, block comments, strings with
    // escapes, numbers, a keyword table and a JSON-style key rule.
    inline constexpr std::string_view kBlockyGrammar = R"j({"format":"arcsyntax","version":1,"name":"Blocky","scope":"source.blocky",
      "brackets":[["{","}"],["(",")"]],
      "foldMarkers":{"begin":"^\\s*//\\s*region\\b","end":"^\\s*//\\s*endregion\\b"},
      "patterns":[
        {"match":"//.*$","scope":"comment.line.blocky"},
        {"begin":"/\\*","end":"\\*/","scope":"comment.block.blocky"},
        {"match":"\"(?:[^\"\\\\]|\\\\.)*\"(?=\\s*:)","scope":"entity.name.key.blocky"},
        {"begin":"\"","end":"\"","escape":"\\\\.","scope":"string.quoted.blocky",
         "patterns":[{"match":"\\\\n","scope":"constant.character.escape.blocky"}]},
        {"match":"[0-9]+","scope":"constant.numeric.blocky"},
        {"match":"(fn)\\s+([a-z]+)","captures":{"1":"storage.type.blocky","2":"entity.name.function.blocky"}},
        {"match":"[a-z]+","keywords":{"keyword.control.blocky":["if","else"]}},
        {"match":"[{}()]","scope":"punctuation.blocky"}]})j";
}
