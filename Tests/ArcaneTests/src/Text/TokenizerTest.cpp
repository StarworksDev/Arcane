#include <catch2/catch_test_macros.hpp>

#include "Helpers/TestAssertScope.hpp"
#include "Helpers/TextGrammarFixtures.hpp"
#include <Arcane/Text/Syntax/StateTable.hpp>
#include <Arcane/Text/Syntax/Tokenizer.hpp>

using namespace Arcane::Text;
using Arcane::Test::CompileTestGrammar;
using Arcane::Test::DescribeRuns;
using Arcane::Test::kBlockyGrammar;

namespace
{
    struct Fixture
    {
        ScopeTable scopes;
        StateTable states;
        MatchScratch scratch{ RegexLimits{} };
        GrammarSnapshot grammar = CompileTestGrammar(kBlockyGrammar, scopes);
        Tokenizer tokenizer{ *grammar, states, scratch };

        std::string Line(std::string_view text, StateId start = StateTable::kRoot)
        {
            last = tokenizer.TokenizeLine(text, start);
            return DescribeRuns(last, scopes);
        }
        LineTokens last;
    };
}

TEST_CASE("Tokenizer: earliest match wins; a tie goes to the first-listed rule", "[text-tokenizer]")
{
    Fixture f;
    // The key rule and the string region both match at 0; the key rule is listed first.
    CHECK(f.Line(R"("a": "b")") == "0:entity.name.key.blocky 3: 5:string.quoted.blocky");
    CHECK(f.Line("x 12 y") == "0: 2:constant.numeric.blocky 4:");
    CHECK(f.Line("") == "");
    CHECK(f.last.endState == StateTable::kRoot);
}

TEST_CASE("Tokenizer: regions span lines; the end state is interned", "[text-tokenizer]")
{
    Fixture f;
    CHECK(f.Line("a /* open") == "0: 2:comment.block.blocky");
    const StateId inComment = f.last.endState;
    CHECK(inComment != StateTable::kRoot);
    CHECK(f.Line("still", inComment) == "0:comment.block.blocky");
    CHECK(f.last.endState == inComment);
    CHECK(f.Line("done */ 7", inComment) == "0:comment.block.blocky 7: 8:constant.numeric.blocky");
    CHECK(f.last.endState == StateTable::kRoot);
    CHECK(f.Line("/* again", StateTable::kRoot) == "0:comment.block.blocky");
    CHECK(f.last.endState == inComment);   // the same stack, the same id
}

TEST_CASE("Tokenizer: escape, nested patterns and content scope inside a string", "[text-tokenizer]")
{
    Fixture f;
    // \n is coloured by the nested rule (listed before escape); \" is consumed by escape without ending the string.
    CHECK(f.Line(R"(x "a\nb\"c" 1)") == "0: 2:string.quoted.blocky 4:constant.character.escape.blocky 6:string.quoted.blocky 11: 12:constant.numeric.blocky");
    for (const TokenRun& r : f.last.runs)
        if (r.byteStart >= 2 && r.byteStart < 11) CHECK((r.flags & kRunString) != 0);
}

TEST_CASE("Tokenizer: captures paint groups; keywords replace the token scope", "[text-tokenizer]")
{
    Fixture f;
    CHECK(f.Line("fn main") == "0:storage.type.blocky 2: 3:entity.name.function.blocky");
    CHECK(f.Line("if x else") == "0:keyword.control.blocky 2: 5:keyword.control.blocky");
}

TEST_CASE("Tokenizer: string and comment flags mark runs for bracket matching", "[text-tokenizer]")
{
    Fixture f;
    (void)f.Line(R"j({ "(" } // )")j");
    REQUIRE(f.last.runs.size() >= 4u);
    CHECK(f.last.runs[0].flags == kRunNone);                  // {
    bool sawString = false, sawComment = false;
    for (const TokenRun& r : f.last.runs)
    {
        sawString |= (r.flags & kRunString) != 0;
        sawComment |= (r.flags & kRunComment) != 0;
    }
    CHECK(sawString);
    CHECK(sawComment);
}

TEST_CASE("Tokenizer: an embedded grammar colours the region's content; the fence closes it from any depth", "[text-tokenizer]")
{
    ScopeTable scopes;
    StateTable states;
    MatchScratch scratch{ RegexLimits{} };
    const GrammarSnapshot inner = CompileTestGrammar(kBlockyGrammar, scopes, 1);
    const GrammarSnapshot outer = CompileTestGrammar(R"({"format":"arcsyntax","version":1,"name":"Doc","scope":"text.doc",
        "patterns":[{"begin":"^```blocky$","end":"^```$","scope":"markup.fence.doc","contentScope":"meta.embedded.doc","embed":"Blocky"},
                    {"match":"\\*[a-z]+\\*","scope":"markup.bold.doc"}]})", scopes, 2, { inner });
    Tokenizer t(*outer, states, scratch);
    LineTokens l0 = t.TokenizeLine("```blocky", StateTable::kRoot);
    CHECK(DescribeRuns(l0, scopes) == "0:markup.fence.doc");
    LineTokens l1 = t.TokenizeLine("12 \"open string", l0.endState);
    CHECK(DescribeRuns(l1, scopes) == "0:constant.numeric.blocky 2:meta.embedded.doc 3:string.quoted.blocky");
    LineTokens l2 = t.TokenizeLine("```", l1.endState);   // inside Blocky's string, the fence still closes everything
    CHECK(DescribeRuns(l2, scopes) == "0:markup.fence.doc");
    CHECK(l2.endState == StateTable::kRoot);
    LineTokens l3 = t.TokenizeLine("*bold* 12", l2.endState);
    CHECK(DescribeRuns(l3, scopes) == "0:markup.bold.doc 6:");   // Doc has no number rule
}

TEST_CASE("Tokenizer: an unresolved embed draws its content in the content scope", "[text-tokenizer]")
{
    ScopeTable scopes;
    StateTable states;
    MatchScratch scratch{ RegexLimits{} };
    const GrammarSnapshot outer = CompileTestGrammar(R"({"format":"arcsyntax","version":1,"name":"Doc","scope":"text.doc",
        "patterns":[{"begin":"<<","end":">>","scope":"punctuation.doc","contentScope":"markup.raw.doc","embed":"Nowhere"}]})", scopes);
    Tokenizer t(*outer, states, scratch);
    CHECK(DescribeRuns(t.TokenizeLine("a <<12>> b", StateTable::kRoot), scopes) == "0: 2:punctuation.doc 4:markup.raw.doc 6:punctuation.doc 8:");
}

TEST_CASE("Tokenizer: empty begin/end matches cannot loop forever", "[text-tokenizer]")
{
    ScopeTable scopes;
    StateTable states;
    MatchScratch scratch{ RegexLimits{} };
    const GrammarSnapshot g = CompileTestGrammar(R"j({"format":"arcsyntax","version":1,"name":"Loop","scope":"s.loop",
        "patterns":[{"begin":"(?=x)","end":"(?=x)","scope":"meta.loop"}]})j", scopes);
    Tokenizer t(*g, states, scratch);
    const LineTokens l = t.TokenizeLine("axxb", StateTable::kRoot);
    // At each 'x' the empty region opens and closes; the 17th empty step force-advances one byte in whatever
    // state it reached: at byte 1 that is the root (an odd step closes), at byte 2 the region (an odd step opens),
    // so 'b' at 3 is region content and the line ends inside it.
    CHECK(DescribeRuns(l, scopes) == "0: 2:meta.loop");
    CHECK(states.Frames(l.endState).size() == 1u);
}

TEST_CASE("Tokenizer: raw invalid UTF-8 bytes tokenize without error", "[text-tokenizer]")
{
    Fixture f;
    const std::string line = std::string("x ") + '\xE9' + " 42 " + '\xFF';
    CHECK(f.Line(line) == "0: 4:constant.numeric.blocky 6:");
}

// Carry (TE3-9 review -> TE3-10): a nested scope inside a string or comment
// region -- a nested match, a capture group, an escape -- ORs in the enclosing
// region's kRunString / kRunComment, or bracket skipping would see it as code.
TEST_CASE("Tokenizer: nested matches, captures and escapes inside a string/comment region carry the region's flags", "[text-tokenizer]")
{
    ScopeTable scopes;
    StateTable states;
    MatchScratch scratch{ RegexLimits{} };
    const GrammarSnapshot g = CompileTestGrammar(R"j({"format":"arcsyntax","version":1,"name":"Nest","scope":"source.nest",
        "patterns":[
          {"begin":"/\\*","end":"\\*/","scope":"comment.block.nest","patterns":[{"match":"TODO","scope":"keyword.todo.nest"}]},
          {"begin":"'","end":"'","escape":"\\\\.","scope":"string.quoted.nest",
           "patterns":[{"match":"(\\$)([a-z]+)","captures":{"1":"punctuation.interp.nest","2":"variable.interp.nest"}}]}]})j", scopes);
    Tokenizer t(*g, states, scratch);
    // 0         1         2
    // 0123456789012345678901
    // /* TODO */ 'a$x\'b' z
    const LineTokens l = t.TokenizeLine(R"(/* TODO */ 'a$x\'b' z)", StateTable::kRoot);
    CHECK(DescribeRuns(l, scopes) ==
          "0:comment.block.nest 3:keyword.todo.nest 7:comment.block.nest 10: 11:string.quoted.nest "
          "13:punctuation.interp.nest 14:variable.interp.nest 15:string.quoted.nest 19:");
    for (const TokenRun& r : l.runs)
    {
        INFO("run at " << r.byteStart);
        if (r.byteStart < 10) CHECK(r.flags == kRunComment);          // keyword.todo is not a comment.* scope itself
        else if (r.byteStart >= 11 && r.byteStart < 19) CHECK(r.flags == kRunString);   // captures and the escape too
        else CHECK(r.flags == kRunNone);
    }
}

// Carry (TE3-8 review -> TE3-10): CompiledRule::embed == -1 means "no embed",
// so the tokenizer tests embed >= 0 before CompiledGrammar::Embed; Embed itself
// now bounds-checks (an out-of-range index answers "unresolved" and reports
// through ARC_ENSURE), and LinkGrammar no longer drops extra snapshots silently.
TEST_CASE("LinkGrammar: more embed snapshots than embed names are reported and the extras dropped", "[text-tokenizer]")
{
    ScopeTable scopes;
    const GrammarSnapshot inner = CompileTestGrammar(kBlockyGrammar, scopes, 1);
    // One embed name, three snapshots: LinkGrammar keeps the first (parallel to EmbedNames) and drops the rest.
    // EXPECTED STDERR: the report fires inside ArcaneText.dll, beyond ArcaneAssertScope's reach (the scope hooks
    // the test exe's handler), so the only sign of it is this case's "[critical] ... Grammar.cpp ... more embed
    // snapshots than the grammar has embed names (extras dropped)" line on stderr.
    const GrammarSnapshot outer = CompileTestGrammar(R"({"format":"arcsyntax","version":1,"name":"Doc","scope":"text.doc",
        "patterns":[{"begin":"<<","end":">>","embed":"Blocky"}]})", scopes, 2, { inner, inner, inner });
    REQUIRE(outer->Rules().EmbedNames().size() == 1u);
    CHECK(outer->Embeds().size() == 1u);
    CHECK(outer->Embed(0) == inner);
}

TEST_CASE("CompiledGrammar::Embed: an out-of-range index is unresolved, never an out-of-bounds read", "[text-tokenizer]")
{
    ScopeTable scopes;
    const GrammarSnapshot inner = CompileTestGrammar(kBlockyGrammar, scopes, 1);
    const GrammarSnapshot outer = CompileTestGrammar(R"({"format":"arcsyntax","version":1,"name":"Doc","scope":"text.doc",
        "patterns":[{"begin":"<<","end":">>","embed":"Blocky"}]})", scopes, 2, { inner });
    REQUIRE(outer->Embeds().size() == 1u);
    CHECK(outer->Embed(0) == inner);
    {
        ArcaneAssertScope guard;
        // Without the bounds check these index m_embeds[-1] and m_embeds[1].
        CHECK(outer->Embed(-1) == nullptr);
        const int afterFirst = guard.Count();
        CHECK(outer->Embed(1) == nullptr);
        // ARC_ENSURE reports once per call site per process (AssertRoutingTest's
        // LATCH NOTE; Grammar.hpp's Embed names this case). The first call here
        // reports at most once -- exactly once unless an earlier out-of-range
        // caller already latched the site, so no exact count is order-safe -- and
        // the second call at the same site never reports again.
        CHECK(afterFirst <= 1);
        CHECK(guard.Count() == afterFirst);
    }

    // A region without an embed (Blocky's string: embed == -1) tokenizes its
    // own nested patterns; it never reaches Embed.
    const GrammarRules& rules = inner->Rules();
    bool sawPlainRegion = false;
    for (std::size_t i = 0; i < rules.RuleCount(); ++i)
        sawPlainRegion |= rules.Rule(static_cast<std::uint32_t>(i)).kind == RuleDesc::Kind::Region &&
                          rules.Rule(static_cast<std::uint32_t>(i)).embed == -1;
    CHECK(sawPlainRegion);
    StateTable states;
    MatchScratch scratch{ RegexLimits{} };
    Tokenizer t(*outer, states, scratch);
    const LineTokens l0 = t.TokenizeLine(R"(<< "a\n)", StateTable::kRoot);   // Doc's region -> Blocky's string region, both open
    CHECK(DescribeRuns(l0, scopes) == "0: 3:string.quoted.blocky 5:constant.character.escape.blocky");
    const LineTokens l1 = t.TokenizeLine(R"(\nb" >>)", l0.endState);
    CHECK(DescribeRuns(l1, scopes) == "0:constant.character.escape.blocky 2:string.quoted.blocky 4:");
    CHECK(l1.endState == StateTable::kRoot);
}
