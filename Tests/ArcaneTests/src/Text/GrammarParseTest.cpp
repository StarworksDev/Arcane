#include <catch2/catch_test_macros.hpp>

#include <Arcane/Text/Syntax/Grammar.hpp>

using namespace Arcane::Text;

namespace
{
    std::string Wrap(std::string_view patterns, std::string_view extra = {})
    {
        return R"({"format":"arcsyntax","version":1,"name":"T","scope":"source.t",)" + std::string(extra) +
               R"("patterns":)" + std::string(patterns) + "}";
    }

    GrammarError ExpectError(std::string_view json)
    {
        const auto g = ParseGrammar(json);
        REQUIRE_FALSE(g.has_value());
        return g.error();
    }
}

TEST_CASE("ParseGrammar: the spec s4.1 JSON example parses completely", "[text-grammar]")
{
    const std::string json = R"json({ "format": "arcsyntax", "version": 1, "name": "JSON", "scope": "source.json",
      "files": [".json", ".ArcMat"], "firstLine": "^\\s*[\\[{]",
      "comment": { "line": "//", "block": ["/*", "*/"] },
      "brackets": [["{","}"], ["[","]"]], "autoClose": [["\"","\""], ["{","}"]],
      "indent": { "increase": "[\\[{]\\s*$", "decrease": "^\\s*[\\]}]" }, "wordChars": "A-Za-z0-9_",
      "symbols": [ { "match": "\"([^\"]+)\"\\s*:", "name": 1, "kind": "key" } ],
      "foldMarkers": { "begin": "//\\s*region", "end": "//\\s*endregion" },
      "lineLocal": false,
      "patterns": [
        { "match": "\"(?:[^\"\\\\]|\\\\.)*\"(?=\\s*:)", "scope": "entity.name.key.json" },
        { "begin": "\"", "end": "\"", "escape": "\\\\.", "scope": "string.quoted.double.json", "contentScope": "string.content.json",
          "patterns": [ { "match": "\\\\n", "scope": "constant.character.escape.json" } ] },
        { "match": "(a)(b)", "scope": "x.t", "captures": { "2": "y.t", "1": "z.t" } },
        { "match": "[a-z]+", "keywords": { "keyword.control.t": ["if", "else"], "constant.language.t": ["true"] } },
        { "begin": "```json", "end": "```", "scope": "markup.fenced.t", "embed": "JSON" } ] })json";
    const auto g = ParseGrammar(json);
    INFO((g ? std::string() : g.error().Text()));
    REQUIRE(g.has_value());
    CHECK(g->name == "JSON");
    CHECK(g->scope == "source.json");
    CHECK(g->files == std::vector<std::string>{ ".json", ".arcmat" });   // lowercased
    CHECK(g->lineComment == "//");
    CHECK(g->blockCommentBegin == "/*");
    CHECK(g->blockCommentEnd == "*/");
    REQUIRE(g->brackets.size() == 2u);
    CHECK(g->brackets[1] == std::pair<char, char>('[', ']'));
    CHECK(g->autoClose.size() == 2u);
    CHECK(g->indentIncrease == "[\\[{]\\s*$");
    REQUIRE(g->symbols.size() == 1u);
    CHECK(g->symbols[0].nameGroup == 1u);
    CHECK(g->foldBegin == "//\\s*region");
    CHECK_FALSE(g->lineLocal);
    REQUIRE(g->patterns.size() == 5u);
    CHECK(g->patterns[0].kind == RuleDesc::Kind::Match);
    CHECK(g->patterns[0].path == "patterns[0]");
    const RuleDesc& region = g->patterns[1];
    CHECK(region.kind == RuleDesc::Kind::Region);
    CHECK(region.escape == "\\\\.");
    CHECK(region.contentScope == "string.content.json");
    REQUIRE(region.patterns.size() == 1u);
    CHECK(region.patterns[0].path == "patterns[1].patterns[0]");
    const RuleDesc& caps = g->patterns[2];
    REQUIRE(caps.captures.size() == 2u);
    CHECK(caps.captures[0].first == 1u);   // sorted by group
    CHECK(caps.captures[0].second == "z.t");
    CHECK(g->patterns[3].keywords.size() == 2u);
    CHECK(g->patterns[4].embed == "JSON");
}

TEST_CASE("ParseGrammar: defaults and the notice key", "[text-grammar]")
{
    const auto g = ParseGrammar(Wrap("[]", R"j("notice":"ported from x (MIT)","lineLocal":true,)j"));
    REQUIRE(g.has_value());
    CHECK(g->wordChars == "A-Za-z0-9_");
    CHECK(g->lineLocal);
    CHECK(g->notice == "ported from x (MIT)");
    CHECK(g->patterns.empty());
}

TEST_CASE("ParseGrammar: every malformed shape is refused with its rule path", "[text-grammar]")
{
    CHECK(ExpectError("{not json").message.find("not valid JSON") != std::string::npos);
    CHECK(ExpectError(R"({"format":"arctheme","version":1,"name":"T","scope":"s","patterns":[]})").message.find("format") != std::string::npos);
    CHECK(ExpectError(R"({"format":"arcsyntax","version":2,"name":"T","scope":"s","patterns":[]})").message.find("version") != std::string::npos);
    CHECK(ExpectError(R"({"format":"arcsyntax","version":1,"scope":"s","patterns":[]})").message.find("name") != std::string::npos);
    CHECK(ExpectError(R"({"format":"arcsyntax","version":1,"name":"T","scope":"s"})").message.find("patterns") != std::string::npos);
    CHECK(ExpectError(Wrap("[]", R"("colour":1,)")).message.find("colour") != std::string::npos);

    GrammarError e = ExpectError(Wrap(R"([{"match":"a","begin":"b","end":"c"}])"));
    CHECK(e.rulePath == "patterns[0]");
    e = ExpectError(Wrap(R"([{"scope":"x"}])"));
    CHECK(e.rulePath == "patterns[0]");
    e = ExpectError(Wrap(R"([{"begin":"a"}])"));
    CHECK(e.rulePath == "patterns[0]");
    CHECK(e.message.find("end") != std::string::npos);
    e = ExpectError(Wrap(R"([{"begin":"a","end":"b","patterns":[{"match":"x","escape":"y"}]}])"));
    CHECK(e.rulePath == "patterns[0].patterns[0]");
    CHECK(e.message.find("escape") != std::string::npos);
    e = ExpectError(Wrap(R"([{"begin":"a","end":"b","embed":"JSON","patterns":[]}])"));
    CHECK(e.message.find("embed") != std::string::npos);
    e = ExpectError(Wrap(R"([{"match":"a","captures":{"one":"x"}}])"));
    CHECK(e.rulePath == "patterns[0].captures");
    e = ExpectError(Wrap(R"([{"match":"a","scope":"bad scope"}])"));
    CHECK(e.message.find("scope") != std::string::npos);
    e = ExpectError(Wrap(R"([{"match":"a","keywords":{"k":[""]}}])"));
    CHECK(e.rulePath == "patterns[0].keywords");
    e = ExpectError(Wrap("[]", R"("brackets":[["{{","}}"]],)"));
    CHECK(e.message.find("brackets") != std::string::npos);
    e = ExpectError(Wrap("[]", R"("foldMarkers":{"begin":"a"},)"));
    CHECK(e.rulePath == "foldMarkers");
    CHECK(e.Text() == "foldMarkers: missing \"end\"");
    e = ExpectError(Wrap("[]", R"("symbols":[{"match":"a","name":-1,"kind":"k"}],)"));
    CHECK(e.message.find("symbols") != std::string::npos);
}

TEST_CASE("ParseGrammar: nesting deeper than the sanity bound is refused", "[text-grammar]")
{
    std::string rules = R"({"match":"x"})";
    for (int i = 0; i < 40; ++i) rules = R"({"begin":"a","end":"b","patterns":[)" + rules + "]}";
    const GrammarError e = ExpectError(Wrap("[" + rules + "]"));
    CHECK(e.message.find("nested") != std::string::npos);
}

namespace
{
    std::size_t Occurrences(const std::string& text, std::string_view needle)
    {
        std::size_t n = 0;
        for (auto at = text.find(needle); at != std::string::npos; at = text.find(needle, at + needle.size())) ++n;
        return n;
    }
}

TEST_CASE("ParseGrammar: an error's Text names its rule path exactly once", "[text-grammar]")
{
    GrammarError e = ExpectError(Wrap(R"([{"begin":"a"}])"));
    CHECK(e.rulePath == "patterns[0]");
    CHECK(e.Text() == "patterns[0]: missing \"end\"");
    e = ExpectError(Wrap(R"([{"begin":"a","end":"b","patterns":[{"match":""}]}])"));
    CHECK(e.rulePath == "patterns[0].patterns[0]");
    CHECK(Occurrences(e.Text(), "patterns[0].patterns[0]") == 1u);
    e = ExpectError(Wrap("[]", R"("indent":{"increase":""},)"));
    CHECK(e.Text() == "indent: \"increase\" must be a non-empty string");
}

TEST_CASE("ParseGrammar: brackets and autoClose failures name their key as the rule path", "[text-grammar]")
{
    GrammarError e = ExpectError(Wrap("[]", R"("brackets":[["{{","}}"]],)"));
    CHECK(e.rulePath == "brackets");
    e = ExpectError(Wrap("[]", R"("brackets":"{}",)"));
    CHECK(e.rulePath == "brackets");
    e = ExpectError(Wrap("[]", R"("autoClose":[["\"",""]],)"));
    CHECK(e.rulePath == "autoClose");
    e = ExpectError(Wrap("[]", R"("autoClose":[["a"]],)"));
    CHECK(e.rulePath == "autoClose");
}

TEST_CASE("ParseGrammar: integers too large for their field are refused, never truncated", "[text-grammar]")
{
    // 4294967297 = 2^32 + 1: a 32-bit narrowing reads it as 1.
    GrammarError e = ExpectError(R"({"format":"arcsyntax","version":4294967297,"name":"T","scope":"s","patterns":[]})");
    CHECK(e.message.find("version") != std::string::npos);
    e = ExpectError(R"({"format":"arcsyntax","version":18446744073709551615,"name":"T","scope":"s","patterns":[]})");
    CHECK(e.message.find("version") != std::string::npos);
    e = ExpectError(Wrap("[]", R"j("symbols":[{"match":"(a)","name":4294967297,"kind":"k"}],)j"));
    CHECK(e.rulePath == "symbols[0]");
    CHECK(e.message.find("name") != std::string::npos);
    e = ExpectError(Wrap("[]", R"j("symbols":[{"match":"(a)","name":18446744073709551615,"kind":"k"}],)j"));
    CHECK(e.rulePath == "symbols[0]");
    const auto ok = ParseGrammar(Wrap("[]", R"j("symbols":[{"match":"(a)","name":1,"kind":"k"}],)j"));
    REQUIRE(ok.has_value());
    CHECK(ok->symbols[0].nameGroup == 1u);
}

TEST_CASE("ParseGrammar: a wrong-typed top-level value is refused", "[text-grammar]")
{
    CHECK(ExpectError(Wrap("[]", R"("files":"x",)")).message.find("files") != std::string::npos);
    CHECK(ExpectError(Wrap("{}")).message.find("patterns") != std::string::npos);
    CHECK(ExpectError(Wrap("[]", R"("lineLocal":"yes",)")).message.find("lineLocal") != std::string::npos);
    CHECK(ExpectError(Wrap("[]", R"("comment":[],)")).message.find("comment") != std::string::npos);
    CHECK(ExpectError(Wrap("[]", R"("symbols":{},)")).rulePath == "symbols");
    CHECK(ExpectError(R"({"format":"arcsyntax","version":"1","name":"T","scope":"s","patterns":[]})").message.find("version") != std::string::npos);
    CHECK(ExpectError(R"({"format":"arcsyntax","version":1,"name":7,"scope":"s","patterns":[]})").message.find("name") != std::string::npos);
}
