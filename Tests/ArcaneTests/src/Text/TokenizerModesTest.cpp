#include <catch2/catch_test_macros.hpp>

#include "Helpers/TextGrammarFixtures.hpp"
#include <Arcane/Text/Core/Rope.hpp>
#include <Arcane/Text/Syntax/StateTable.hpp>
#include <Arcane/Text/Syntax/Tokenizer.hpp>

#include <mutex>

using namespace Arcane::Text;
using Arcane::Test::CompileTestGrammar;
using Arcane::Test::DescribeRuns;
using Arcane::Test::kBlockyGrammar;

namespace
{
    struct RecordingSink final : ISyntaxProblemSink
    {
        std::mutex m;
        std::vector<std::string> hits;
        void RegexLimitHit(const CompiledGrammar& g, std::uint32_t rule, std::string_view which) override
        {
            std::lock_guard lock(m);
            hits.push_back(g.Name() + "#" + std::to_string(rule) + ":" + std::string(which));
        }
    };
}

TEST_CASE("Tokenizer modes: a line over the cap is cut there, drawn plain after it, and resyncs to the root", "[text-tokenizer]")
{
    ScopeTable scopes; StateTable states; MatchScratch scratch{ RegexLimits{} };
    const GrammarSnapshot g = CompileTestGrammar(kBlockyGrammar, scopes);
    Tokenizer t(*g, states, scratch);
    TokenizeOptions opt;
    opt.longLineMaxBytes = 8;
    // "/* open " fills the cap with an open comment; the next line must still start at the root.
    const LineTokens l = t.TokenizeLine("/* open comment that runs on", StateTable::kRoot, opt);
    CHECK(l.capped);
    CHECK(DescribeRuns(l, scopes) == "0:comment.block.blocky 8:");
    CHECK(l.endState == StateTable::kRoot);
    const LineTokens next = t.TokenizeLine("12", l.endState, opt);
    CHECK(DescribeRuns(next, scopes) == "0:constant.numeric.blocky");
    // At exactly the cap nothing is cut.
    const LineTokens exact = t.TokenizeLine("12345678", StateTable::kRoot, opt);
    CHECK_FALSE(exact.capped);
}

TEST_CASE("Tokenizer modes: CopyRowForTokenize copies cap+1 bytes; results match the full line", "[text-tokenizer]")
{
    ScopeTable scopes; StateTable states; MatchScratch scratch{ RegexLimits{} };
    const GrammarSnapshot g = CompileTestGrammar(kBlockyGrammar, scopes);
    Tokenizer t(*g, states, scratch);
    const std::string longLine = "if " + std::string(1000, 'x') + " 12";
    const Rope rope = Rope::FromUtf8("a\n" + longLine + "\nb");
    std::string copy;
    CopyRowForTokenize(rope, 1, 16, copy);
    CHECK(copy.size() == 17u);
    TokenizeOptions opt;
    opt.longLineMaxBytes = 16;
    CHECK(DescribeRuns(t.TokenizeLine(copy, StateTable::kRoot, opt), scopes) ==
          DescribeRuns(t.TokenizeLine(longLine, StateTable::kRoot, opt), scopes));
    CopyRowForTokenize(rope, 2, 16, copy);
    CHECK(copy == "b");
    CopyRowForTokenize(rope, 1, 0, copy);
    CHECK(copy == longLine);
}

TEST_CASE("Tokenizer modes: line-local grammars start at the root and force-close open regions", "[text-tokenizer]")
{
    ScopeTable scopes; StateTable states; MatchScratch scratch{ RegexLimits{} };
    const GrammarSnapshot g = CompileTestGrammar(R"j({"format":"arcsyntax","version":1,"name":"Kv","scope":"source.kv","lineLocal":true,
        "patterns":[{"begin":"\"","end":"\"","scope":"string.quoted.kv"},{"match":"^[a-z]+(?==)","scope":"entity.name.key.kv"}]})j", scopes);
    Tokenizer t(*g, states, scratch);
    const LineTokens a = t.TokenizeLine("title=\"unterminated", StateTable::kRoot);
    CHECK(DescribeRuns(a, scopes) == "0:entity.name.key.kv 5: 6:string.quoted.kv");
    CHECK(a.endState == StateTable::kRoot);
    // Even when handed a non-root start, a line-local line starts at the root.
    const LineTokens b = t.TokenizeLine("next=1", 12345);
    CHECK(DescribeRuns(b, scopes) == "0:entity.name.key.kv 4:");
}

TEST_CASE("Tokenizer modes: the per-line budget yields a partial line that resumes to the identical result", "[text-tokenizer]")
{
    ScopeTable scopes; StateTable states; MatchScratch scratch{ RegexLimits{} };
    const GrammarSnapshot g = CompileTestGrammar(kBlockyGrammar, scopes);
    Tokenizer t(*g, states, scratch);
    std::string line;
    for (int i = 0; i < 200; ++i) line += "if 12 \"s\" ";
    const LineTokens full = t.TokenizeLine(line, StateTable::kRoot);

    std::uint64_t now = 0;
    const std::function<std::uint64_t()> clock = [&now] { return now += 10; };   // every read advances 10 us
    TokenizeOptions opt;
    opt.lineBudgetUs = 200;
    opt.clock = &clock;
    LineTokens part = t.TokenizeLine(line, StateTable::kRoot, opt);
    REQUIRE(part.partial);
    CHECK(part.resumeAt > 0u);
    CHECK(part.resumeAt < line.size());
    int resumes = 0;
    while (part.partial && resumes < 1000)
    {
        t.ResumeLine(line, part, opt);
        ++resumes;
    }
    CHECK(resumes > 1);
    CHECK_FALSE(part.partial);
    CHECK(DescribeRuns(part, scopes) == DescribeRuns(full, scopes));
    CHECK(part.endState == full.endState);
}

TEST_CASE("Tokenizer modes: a catastrophic rule hits the match limit, is reported, skipped for the line, and the line completes", "[text-tokenizer]")
{
    ScopeTable scopes; StateTable states; MatchScratch scratch{ RegexLimits{ 5000, 0 } };
    const GrammarSnapshot g = CompileTestGrammar(R"j({"format":"arcsyntax","version":1,"name":"Bad","scope":"source.bad",
        "patterns":[{"match":"(a+)+$","scope":"invalid.bad"},{"begin":"\"","end":"\"","scope":"string.quoted.bad"},
                    {"match":"[0-9]+","scope":"constant.numeric.bad"}]})j", scopes);
    Tokenizer t(*g, states, scratch);
    RecordingSink sink;
    TokenizeOptions opt;
    opt.problems = &sink;
    // Two string regions open and close after the hit, so the root candidates are rebuilt twice: a disabled
    // rule must stay disabled across those rebuilds.
    const LineTokens l = t.TokenizeLine("12 \"x\" " + std::string(40, 'a') + "b \"y\" 34", StateTable::kRoot, opt);
    CHECK(DescribeRuns(l, scopes) == "0:constant.numeric.bad 2: 3:string.quoted.bad 6: 49:string.quoted.bad 52: 53:constant.numeric.bad");
    REQUIRE(sink.hits.size() == 1u);   // reported once for the line, not once per position or per rebuild
    CHECK(sink.hits[0] == "Bad#0:match");
}

TEST_CASE("Tokenizer modes: a limit-disabled rule stays disabled across a budget resume and is reported once", "[text-tokenizer]")
{
    ScopeTable scopes; StateTable states; MatchScratch scratch{ RegexLimits{ 5000, 0 } };
    const GrammarSnapshot g = CompileTestGrammar(R"j({"format":"arcsyntax","version":1,"name":"Bad","scope":"source.bad",
        "patterns":[{"match":"(a+)+$","scope":"invalid.bad"},{"match":"[0-9]+","scope":"constant.numeric.bad"}]})j", scopes);
    Tokenizer t(*g, states, scratch);
    // From byte 0 the catastrophic rule hits the limit on the 40 a's + 'b'. From any position past that block a
    // re-search MATCHES the trailing "aaa" -- so a resume that forgot the disabled rule would colour it.
    std::string line = std::string(40, 'a') + "b";
    for (int i = 0; i < 20; ++i) line += " 1";
    line += " aaa";

    RecordingSink fullSink;
    TokenizeOptions fullOpt;
    fullOpt.problems = &fullSink;
    const LineTokens full = t.TokenizeLine(line, StateTable::kRoot, fullOpt);
    CHECK(DescribeRuns(full, scopes).find("invalid.bad") == std::string::npos);
    CHECK(fullSink.hits.size() == 1u);

    std::uint64_t now = 0;
    const std::function<std::uint64_t()> clock = [&now] { return now += 10; };
    RecordingSink partSink;
    TokenizeOptions opt;
    opt.lineBudgetUs = 1;   // every 16th step stops the line
    opt.clock = &clock;
    opt.problems = &partSink;
    LineTokens part = t.TokenizeLine(line, StateTable::kRoot, opt);
    REQUIRE(part.partial);
    CHECK(part.resume.disabled.size() == 1u);
    int resumes = 0;
    while (part.partial && resumes < 1000)
    {
        t.ResumeLine(line, part, opt);
        ++resumes;
    }
    CHECK(resumes >= 1);
    CHECK_FALSE(part.partial);
    CHECK(DescribeRuns(part, scopes) == DescribeRuns(full, scopes));
    CHECK(part.endState == full.endState);
    CHECK(partSink.hits.size() == 1u);       // not re-reported on resume
    CHECK(part.resume.disabled.empty());     // a complete line carries no resume state
}

TEST_CASE("Tokenizer modes: a budget stop inside a run of empty steps resumes with the zero-width counter", "[text-tokenizer]")
{
    ScopeTable scopes; StateTable states; MatchScratch scratch{ RegexLimits{} };
    // At every 'x' the empty region opens and closes: 17 empty steps, then a force-advance of one code point.
    const GrammarSnapshot g = CompileTestGrammar(R"j({"format":"arcsyntax","version":1,"name":"Loop","scope":"s.loop",
        "patterns":[{"begin":"(?=x)","end":"(?=x)","scope":"meta.loop"}]})j", scopes);
    Tokenizer t(*g, states, scratch);
    const std::string line(64, 'x');
    const LineTokens full = t.TokenizeLine(line, StateTable::kRoot);
    REQUIRE_FALSE(full.partial);

    std::uint64_t now = 0;
    const std::function<std::uint64_t()> clock = [&now] { return now += 10; };
    TokenizeOptions opt;
    opt.lineBudgetUs = 1;   // stops after 16 steps -- one short of the force-advance
    opt.clock = &clock;
    LineTokens part = t.TokenizeLine(line, StateTable::kRoot, opt);
    REQUIRE(part.partial);
    CHECK(part.resumeAt == 0u);
    CHECK(part.resume.noProgress == 16u);
    int resumes = 0;
    while (part.partial && resumes < 10000)
    {
        t.ResumeLine(line, part, opt);
        ++resumes;
    }
    CHECK_FALSE(part.partial);   // with the counter reset on resume, the line would stop at byte 0 forever
    CHECK(DescribeRuns(part, scopes) == DescribeRuns(full, scopes));
    CHECK(part.endState == full.endState);
}

TEST_CASE("Tokenizer modes: a budget stop that lands exactly at end of line still resumes, so a zero-width end closes there", "[text-tokenizer]")
{
    ScopeTable scopes; StateTable states; MatchScratch scratch{ RegexLimits{} };
    // "#" opens the region (step 1) and fifteen "a" matches (steps 2..16) reach the end of the line; the budget
    // check before step 17 fires at pos == size, where only the zero-width end "$" is left to match.
    const GrammarSnapshot g = CompileTestGrammar(R"j({"format":"arcsyntax","version":1,"name":"Eol","scope":"source.eol",
        "patterns":[{"begin":"#","end":"$","scope":"comment.line.x","patterns":[{"match":"a","scope":"k.x"}]}]})j", scopes);
    Tokenizer t(*g, states, scratch);
    const std::string line = "#" + std::string(15, 'a');
    const LineTokens full = t.TokenizeLine(line, StateTable::kRoot);
    REQUIRE_FALSE(full.partial);
    REQUIRE(full.endState == StateTable::kRoot);   // the unbudgeted run closes the region at EOL

    std::uint64_t now = 0;
    const std::function<std::uint64_t()> clock = [&now] { return now += 10; };
    TokenizeOptions opt;
    opt.lineBudgetUs = 1;   // every 16th step stops the line
    opt.clock = &clock;
    LineTokens part = t.TokenizeLine(line, StateTable::kRoot, opt);
    int resumes = 0;
    while (part.partial && resumes < 1000)
    {
        t.ResumeLine(line, part, opt);
        ++resumes;
    }
    CHECK(resumes == 0);   // the stop that would land at end of line never fires: the zero-width end closes in the first call
    CHECK_FALSE(part.partial);
    CHECK(part.endState == full.endState);   // incremental == full (spec s4.3, s11.2)
    CHECK(DescribeRuns(part, scopes) == DescribeRuns(full, scopes));
    REQUIRE(part.runs.size() == full.runs.size());
    for (std::size_t i = 0; i < full.runs.size(); ++i)
    {
        CHECK(part.runs[i].byteStart == full.runs[i].byteStart);
        CHECK(part.runs[i].scope == full.runs[i].scope);
        CHECK(part.runs[i].flags == full.runs[i].flags);
    }

    // A longer line ("#" + 30 "a", 31 steps) is stopped mid-line by the same budget, resumes, and still equals the unbudgeted run.
    const std::string longLine = "#" + std::string(30, 'a');
    const LineTokens longFull = t.TokenizeLine(longLine, StateTable::kRoot);
    REQUIRE_FALSE(longFull.partial);
    now = 0;
    LineTokens longPart = t.TokenizeLine(longLine, StateTable::kRoot, opt);
    CHECK(longPart.partial);   // a mid-line budget stop does fire here
    int longResumes = 0;
    while (longPart.partial && longResumes < 1000)
    {
        t.ResumeLine(longLine, longPart, opt);
        ++longResumes;
    }
    CHECK(longResumes >= 1);
    CHECK_FALSE(longPart.partial);
    CHECK(longPart.endState == longFull.endState);
    CHECK(DescribeRuns(longPart, scopes) == DescribeRuns(longFull, scopes));
}

TEST_CASE("Tokenizer modes: fold markers are detected per line", "[text-tokenizer]")
{
    ScopeTable scopes; StateTable states; MatchScratch scratch{ RegexLimits{} };
    const GrammarSnapshot g = CompileTestGrammar(kBlockyGrammar, scopes);
    Tokenizer t(*g, states, scratch);
    CHECK(t.TokenizeLine("  // region Lighting", StateTable::kRoot).foldMarker == FoldMarker::Begin);
    CHECK(t.TokenizeLine("// endregion", StateTable::kRoot).foldMarker == FoldMarker::End);
    CHECK(t.TokenizeLine("x // region", StateTable::kRoot).foldMarker == FoldMarker::None);
}

namespace
{
    // Runs with their bracket-skipping flags: "start:scope/S", "/C", "/SC" or "/-".
    std::string DescribeRunFlags(const LineTokens& t, const ScopeTable& scopes)
    {
        std::string out;
        for (const TokenRun& r : t.runs)
        {
            if (!out.empty()) out += ' ';
            out += std::to_string(r.byteStart) + ':' + scopes.Name(r.scope) + '/';
            if (r.flags & kRunString) out += 'S';
            if (r.flags & kRunComment) out += 'C';
            if (r.flags == kRunNone) out += '-';
        }
        return out;
    }
}

// CARRY (TE3-10 -> TE3-11): a nested scope inside a string/comment region ORs in the region's kRunString /
// kRunComment flags. The cap, root resync, line-local force-close and the budget cut-off must not lose them.
TEST_CASE("Tokenizer modes: nested scopes keep the enclosing string flags across the cap, line-local close and budget resume", "[text-tokenizer]")
{
    ScopeTable scopes; StateTable states; MatchScratch scratch{ RegexLimits{} };
    {
        const GrammarSnapshot g = CompileTestGrammar(kBlockyGrammar, scopes);
        Tokenizer t(*g, states, scratch);

        // Long-line cap: the bytes "ab\nc\"d (backslash escapes) cut at 10 inside the open string. The nested escape
        // scope and the escape keep kRunString up to the cap; the plain tail and the next line (root resync) carry none.
        TokenizeOptions cap;
        cap.longLineMaxBytes = 10;
        const LineTokens capped = t.TokenizeLine(R"("ab\nc\"d)" + std::string(40, 'z'), StateTable::kRoot, cap);
        REQUIRE(capped.capped);
        CHECK(DescribeRunFlags(capped, scopes) ==
              "0:string.quoted.blocky/S 3:constant.character.escape.blocky/S 5:string.quoted.blocky/S 10:/-");
        CHECK(capped.endState == StateTable::kRoot);
        CHECK(DescribeRunFlags(t.TokenizeLine("12", capped.endState, cap), scopes) == "0:constant.numeric.blocky/-");

        // Budget cut-off: stopping inside strings and resuming must give the same runs AND flags.
        std::string line;
        for (int i = 0; i < 60; ++i) line += R"("a\nb\"c" /* x "\n" */ 7 )";
        const LineTokens full = t.TokenizeLine(line, StateTable::kRoot);
        REQUIRE(DescribeRunFlags(full, scopes).find("constant.character.escape.blocky/S") != std::string::npos);
        std::uint64_t now = 0;
        const std::function<std::uint64_t()> clock = [&now] { return now += 10; };
        TokenizeOptions budget;
        budget.lineBudgetUs = 1;   // every 16th step stops the line
        budget.clock = &clock;
        LineTokens part = t.TokenizeLine(line, StateTable::kRoot, budget);
        REQUIRE(part.partial);
        int resumes = 0;
        while (part.partial && resumes < 1000)
        {
            t.ResumeLine(line, part, budget);
            ++resumes;
        }
        CHECK(resumes > 1);
        CHECK_FALSE(part.partial);
        CHECK(DescribeRunFlags(part, scopes) == DescribeRunFlags(full, scopes));
        CHECK(part.endState == full.endState);
    }
    {
        // Line-local force-close: the unterminated string closes at the line end; its nested escape keeps kRunString.
        const GrammarSnapshot g = CompileTestGrammar(R"j({"format":"arcsyntax","version":1,"name":"Kv2","scope":"source.kv2","lineLocal":true,
            "patterns":[{"begin":"\"","end":"\"","scope":"string.quoted.kv2","patterns":[{"match":"\\\\.","scope":"constant.character.escape.kv2"}]}]})j", scopes);
        Tokenizer t(*g, states, scratch);
        const LineTokens l = t.TokenizeLine(R"(k="a\tb)", StateTable::kRoot);
        CHECK(DescribeRunFlags(l, scopes) == "0:/- 2:string.quoted.kv2/S 4:constant.character.escape.kv2/S 6:string.quoted.kv2/S");
        CHECK(l.endState == StateTable::kRoot);
    }
}
