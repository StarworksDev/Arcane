#include <catch2/catch_test_macros.hpp>

#include <Arcane/Text/Syntax/StyleLine.hpp>

using namespace Arcane::Text;

namespace
{
    LineTokens Runs(std::vector<TokenRun> runs)
    {
        LineTokens t;
        t.runs = std::move(runs);
        return t;
    }
}

TEST_CASE("StyleLine: plain, styled, merged, partial and capped lines", "[text-view]")
{
    ScopeTable scopes;
    const ScopeId str = scopes.Intern("string.quoted.x"), num = scopes.Intern("constant.numeric.x"), kw = scopes.Intern("keyword.x");
    const ScopeStyle red{ PackRgba(255, 0, 0, 255), true, false, false };
    ScopeMap map(scopes, { { "string", red }, { "constant", red }, { "keyword", { PackRgba(0, 0, 255, 255), true, false, true } } });
    std::vector<StyledSpan> out;

    StyleLine(10, nullptr, map, out);   // not ready: one plain span
    REQUIRE(out.size() == 1u);
    CHECK(out[0].begin == 0u); CHECK(out[0].end == 10u); CHECK_FALSE(out[0].style.hasColor);

    StyleLine(0, nullptr, map, out);
    CHECK(out.empty());

    const LineTokens t = Runs({ { 0, kw }, { 2, 0 }, { 3, str }, { 6, num } });
    StyleLine(8, &t, map, out);         // string and number share red: merged
    REQUIRE(out.size() == 3u);
    CHECK(out[0].begin == 0u); CHECK(out[0].end == 2u); CHECK(out[0].style.bold);
    CHECK(out[1].begin == 2u); CHECK(out[1].end == 3u); CHECK_FALSE(out[1].style.hasColor);
    CHECK(out[2].begin == 3u); CHECK(out[2].end == 8u); CHECK(out[2].style == red);

    LineTokens partial = t;
    partial.partial = true;
    partial.resumeAt = 4;
    StyleLine(8, &partial, map, out);   // tokenized up to 4; the rest plain
    REQUIRE(out.size() == 4u);
    CHECK(out[2].end == 4u);
    CHECK(out[3].begin == 4u); CHECK(out[3].end == 8u); CHECK_FALSE(out[3].style.hasColor);

    const LineTokens capped = Runs({ { 0, str }, { 5, 0 } });
    StyleLine(100, &capped, map, out);  // a capped line's last run is plain to the end
    REQUIRE(out.size() == 2u);
    CHECK(out[1].begin == 5u); CHECK(out[1].end == 100u); CHECK_FALSE(out[1].style.hasColor);
}
