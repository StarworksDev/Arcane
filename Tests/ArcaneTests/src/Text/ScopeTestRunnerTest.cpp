#include <catch2/catch_test_macros.hpp>

#include "Helpers/TextGrammarFixtures.hpp"
#include <Arcane/Text/Syntax/GrammarRegistry.hpp>
#include <Arcane/Text/Syntax/ScopeTest.hpp>

using namespace Arcane::Text;

namespace
{
    struct Fixture
    {
        GrammarRegistry reg;
        MatchScratch scratch{ RegexLimits{} };
        Fixture()
        {
            reg.RegisterPluginGrammar("tests", "Blocky", std::string(Arcane::Test::kBlockyGrammar));
            reg.Reload();
        }
        ScopeTestResult Run(std::string_view text) { return RunScopeTest(text, reg, scratch); }
    };
}

TEST_CASE("Scope tests: carets, <-, negation, prefix match and none", "[text-scopetest]")
{
    Fixture f;
    const ScopeTestResult r = f.Run("#! arcsyntax-test grammar=\"Blocky\" marker=\"//\"\n"
                                    "if 12 \"s\"\n"
                                    "// <- keyword.control.blocky\n"
                                    "//^ - keyword\n"
                                    "// ^^ constant.numeric\n"
                                    "//    ^^^ string\n"
                                    "x\n"
                                    "// <- none\n");
    INFO(r.Report());
    CHECK(r.Passed());
    CHECK(r.grammar == "Blocky");
    CHECK(r.assertions == 8u);
}

TEST_CASE("Scope tests: a wrong expectation reports file line, source line, column, expected and actual", "[text-scopetest]")
{
    Fixture f;
    const ScopeTestResult r = f.Run("#! arcsyntax-test grammar=\"Blocky\" marker=\"//\"\nif 12\n// ^ string\n");
    REQUIRE_FALSE(r.Passed());
    REQUIRE(r.failures.size() == 1u);
    CHECK(r.failures[0].fileLine == 3u);
    CHECK(r.failures[0].sourceLine == 2u);
    CHECK(r.failures[0].column == 3u);
    CHECK(r.failures[0].expected == "string");
    CHECK(r.failures[0].actual == "constant.numeric.blocky");
    CHECK(r.Report().find("constant.numeric.blocky") != std::string::npos);
}

TEST_CASE("Scope tests: assertion lines never reach the tokenizer (state flows across them)", "[text-scopetest]")
{
    Fixture f;
    const ScopeTestResult r = f.Run("#! arcsyntax-test grammar=\"Blocky\" marker=\"//\"\n"
                                    "a /* open\n"
                                    "//  ^^ comment.block\n"
                                    "still\n"
                                    "// <- comment.block.blocky\n");
    INFO(r.Report());
    CHECK(r.Passed());
}

TEST_CASE("Scope tests: malformed, misplaced and missing assertions fail; an unknown grammar is an error", "[text-scopetest]")
{
    Fixture f;
    CHECK_FALSE(f.Run("#! arcsyntax-test grammar=\"Blocky\" marker=\"//\"\nif\n//^^keyword\n").Passed());      // no space before scope
    CHECK_FALSE(f.Run("#! arcsyntax-test grammar=\"Blocky\" marker=\"//\"\n// <- keyword\nif\n").Passed());    // before any source
    CHECK_FALSE(f.Run("#! arcsyntax-test grammar=\"Blocky\" marker=\"//\"\nif\n//    ^ keyword\n").Passed());  // past the end
    CHECK_FALSE(f.Run("#! arcsyntax-test grammar=\"Blocky\" marker=\"//\"\nif 1\n").Passed());                 // zero assertions
    const ScopeTestResult unknown = f.Run("#! arcsyntax-test grammar=\"Nope\" marker=\"//\"\nx\n// <- none\n");
    CHECK_FALSE(unknown.Passed());
    CHECK(unknown.error.find("Nope") != std::string::npos);
    CHECK_FALSE(f.Run("not a header\n").Passed());
    CHECK(f.Run("#! arcsyntax-test grammar=\"Blocky\" marker=\"//\"\r\nif\r\n// <- keyword\r\n").Passed());      // CRLF
}
