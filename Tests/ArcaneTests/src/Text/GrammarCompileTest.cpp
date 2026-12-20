#include <catch2/catch_test_macros.hpp>

#include <Arcane/Text/Syntax/Grammar.hpp>
#include <Arcane/Text/Syntax/Scope.hpp>

using namespace Arcane::Text;

namespace
{
    GrammarDesc Desc(std::string_view json)
    {
        auto d = ParseGrammar(json);
        INFO((d ? std::string() : d.error().Text()));
        REQUIRE(d.has_value());
        return std::move(*d);
    }
}

TEST_CASE("CompileGrammarRules: rules, scopes, flags, captures, keywords, children", "[text-grammar]")
{
    ScopeTable scopes;
    const auto rules = CompileGrammarRules(Desc(R"j({"format":"arcsyntax","version":1,"name":"T","scope":"source.t",
        "wordChars":"A-Za-z_","firstLine":"^#!t","foldMarkers":{"begin":"region","end":"endregion"},
        "symbols":[{"match":"fn (\\w+)","name":1,"kind":"function"}],
        "patterns":[
          {"match":"(a)(b)","scope":"x.t","captures":{"2":"string.y.t"}},
          {"begin":"\"","end":"\"","escape":"\\\\.","scope":"string.quoted.t","contentScope":"string.body.t",
           "patterns":[{"match":"\\\\n","scope":"constant.character.escape.t"}]},
          {"match":"[a-z]+","keywords":{"keyword.control.t":["if","else"]}},
          {"begin":"/\\*","end":"\\*/","scope":"comment.block.t"}]})j"), scopes);
    REQUIRE(rules.has_value());
    const GrammarRules& g = **rules;
    CHECK(g.Name() == "T");
    CHECK(scopes.Name(g.RootScope()) == "source.t");
    REQUIRE(g.RootRules().size() == 4u);
    const CompiledRule& m = g.Rule(g.RootRules()[0]);
    CHECK(m.kind == RuleDesc::Kind::Match);
    CHECK(m.match->CaptureCount() == 2u);
    REQUIRE(m.captures.size() == 1u);
    CHECK(m.captures[0].first == 2u);
    CHECK(m.captures[0].second.flags == kRunString);
    const CompiledRule& str = g.Rule(g.RootRules()[1]);
    CHECK(str.kind == RuleDesc::Kind::Region);
    CHECK(str.end != nullptr);
    CHECK(str.escape != nullptr);
    CHECK(scopes.Name(str.contentScope.id) == "string.body.t");
    CHECK(str.contentFlags == kRunString);
    REQUIRE(str.children.size() == 1u);
    CHECK(scopes.Name(g.Rule(str.children[0]).scope.id) == "constant.character.escape.t");
    const CompiledRule& kw = g.Rule(g.RootRules()[2]);
    REQUIRE(kw.keywords.contains(std::string_view("else")));
    CHECK(scopes.Name(kw.keywords.find(std::string_view("else"))->second.id) == "keyword.control.t");
    CHECK(g.Rule(g.RootRules()[3]).scope.flags == kRunComment);
    CHECK(g.FirstLine() != nullptr);
    CHECK(g.FoldBegin() != nullptr);
    CHECK(g.WordClass() != nullptr);
    REQUIRE(g.Symbols().size() == 1u);
    CHECK(g.Symbols()[0].kind == "function");
}

TEST_CASE("CompileGrammarRules: a bad regex is an error naming the rule and field", "[text-grammar]")
{
    ScopeTable scopes;
    const auto r = CompileGrammarRules(Desc(R"j({"format":"arcsyntax","version":1,"name":"T","scope":"s.t",
        "patterns":[{"match":"ok"},{"begin":"a","end":"(unclosed","scope":"x.t"}]})j"), scopes);
    REQUIRE_FALSE(r.has_value());
    CHECK(r.error().rulePath == "patterns[1].end");
    CHECK(r.error().message.find("missing closing parenthesis") != std::string::npos);
}

TEST_CASE("CompileGrammarRules: a bad regex in a nested rule is an error value naming the RuleDesc path", "[text-grammar]")
{
    ScopeTable scopes;
    const auto badMatch = CompileGrammarRules(Desc(R"j({"format":"arcsyntax","version":1,"name":"T","scope":"s.t",
        "patterns":[{"begin":"a","end":"b","patterns":[{"match":"ok"},{"match":"[unclosed"}]}]})j"), scopes);
    REQUIRE_FALSE(badMatch.has_value());
    CHECK(badMatch.error().rulePath == "patterns[0].patterns[1].match");
    CHECK(badMatch.error().message.find("(at offset ") != std::string::npos);

    const auto badBegin = CompileGrammarRules(Desc(R"j({"format":"arcsyntax","version":1,"name":"T","scope":"s.t",
        "patterns":[{"begin":"a","end":"b","patterns":[{"match":"ok"},{"begin":"(x","end":"y"}]}]})j"), scopes);
    REQUIRE_FALSE(badBegin.has_value());
    CHECK(badBegin.error().rulePath == "patterns[0].patterns[1].begin");
    CHECK(badBegin.error().message.find("missing closing parenthesis") != std::string::npos);
}

TEST_CASE("CompileGrammarRules: a capture group beyond the pattern's groups is refused", "[text-grammar]")
{
    ScopeTable scopes;
    const auto r = CompileGrammarRules(Desc(R"j({"format":"arcsyntax","version":1,"name":"T","scope":"s.t",
        "patterns":[{"match":"(a)","captures":{"3":"x.t"}}]})j"), scopes);
    REQUIRE_FALSE(r.has_value());
    CHECK(r.error().rulePath == "patterns[0].captures");
}

TEST_CASE("CompileGrammarRules: a pattern text compiles once -- every rule that repeats it shares the Regex", "[text-grammar]")
{
    // .arcsyntax has no include, so a grammar with nested regions (Python's brackets, Rust's nested comments)
    // repeats the same rule text at every level: ~1600 patterns but ~40 distinct ones in Python.arcsyntax. A
    // compiled Regex is immutable and shared read-only (spec s4.2), so one compile per distinct text suffices.
    ScopeTable scopes;
    const auto rules = CompileGrammarRules(Desc(R"j({"format":"arcsyntax","version":1,"name":"T","scope":"s.t",
        "patterns":[
          {"begin":"\\[","end":"\\]","patterns":[
            {"match":"#.*$","scope":"comment.a.t"},
            {"begin":"\\[","end":"\\]","escape":"\\\\.","patterns":[{"match":"#.*$","scope":"comment.b.t"}]}]},
          {"match":"#.*$"},
          {"match":"\\]"}]})j"), scopes);
    REQUIRE(rules.has_value());
    const GrammarRules& g = **rules;
    REQUIRE(g.RootRules().size() == 3u);
    const CompiledRule& outer = g.Rule(g.RootRules()[0]);
    REQUIRE(outer.children.size() == 2u);
    const CompiledRule& inner = g.Rule(outer.children[1]);
    CHECK(outer.match.get() == inner.match.get());                                 // the same begin text
    CHECK(outer.end.get() == inner.end.get());                                     // the same end text
    CHECK(g.Rule(g.RootRules()[2]).match.get() == outer.end.get());               // a match equal to an end
    const Regex* comment = g.Rule(g.RootRules()[1]).match.get();
    CHECK(g.Rule(outer.children[0]).match.get() == comment);                      // scopes differ, the regex does not
    CHECK(g.Rule(inner.children[0]).match.get() == comment);
    CHECK(outer.match.get() != outer.end.get());                                   // different texts stay apart
    CHECK(scopes.Name(g.Rule(inner.children[0]).scope.id) == "comment.b.t");
}

TEST_CASE("LinkGrammar: embeds are resolved by name, versions are stamped, rules are shared", "[text-grammar]")
{
    ScopeTable scopes;
    const auto inner = CompileGrammarRules(Desc(R"j({"format":"arcsyntax","version":1,"name":"Inner","scope":"source.inner","patterns":[]})j"), scopes);
    const auto outer = CompileGrammarRules(Desc(R"j({"format":"arcsyntax","version":1,"name":"Outer","scope":"text.outer",
        "patterns":[{"begin":"<<","end":">>","embed":"Inner"},{"begin":"\\[","end":"\\]","embed":"Inner"},{"begin":"\\{","end":"\\}","embed":"Missing"}]})j"), scopes);
    REQUIRE(inner.has_value());
    REQUIRE(outer.has_value());
    CHECK((*outer)->EmbedNames() == std::vector<std::string>{ "Inner", "Missing" });
    CHECK((*outer)->Rule((*outer)->RootRules()[1]).embed == 0);
    const GrammarSnapshot innerSnap = LinkGrammar(*inner, {}, 7);
    const GrammarSnapshot outerSnap = LinkGrammar(*outer, { innerSnap, nullptr }, 8);
    CHECK(innerSnap->grammarVersion() == 7u);
    CHECK(outerSnap->grammarVersion() == 8u);
    CHECK(outerSnap->Embed(0) == innerSnap);
    CHECK(outerSnap->Embed(1) == nullptr);
    const GrammarSnapshot relinked = LinkGrammar(outerSnap->RulesPtr(), { innerSnap, nullptr }, 9);
    CHECK(relinked->RulesPtr() == outerSnap->RulesPtr());   // regexes are compiled once
    CHECK(relinked->grammarVersion() == 9u);
}

TEST_CASE("MakePlainTextGrammar: line-local, no rules, text.plain", "[text-grammar]")
{
    ScopeTable scopes;
    const GrammarSnapshot plain = MakePlainTextGrammar(scopes, 1);
    CHECK(plain->Name() == "Plain Text");
    CHECK(plain->LineLocal());
    CHECK(plain->Rules().RootRules().empty());
    CHECK(scopes.Name(plain->Rules().RootScope()) == "text.plain");
}
