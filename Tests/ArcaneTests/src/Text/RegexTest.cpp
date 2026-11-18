#include <catch2/catch_test_macros.hpp>

#include <Arcane/Text/Syntax/Regex.hpp>

#include <string>
#include <type_traits>
#include <utility>
#include <thread>
#include <vector>

using namespace Arcane::Text;

namespace
{
    std::shared_ptr<const Regex> MustCompile(std::string_view pattern, RegexOptions options = RegexOptions::None)
    {
        auto re = Regex::Compile(pattern, options);
        INFO(std::string(pattern) << ": " << (re ? std::string() : re.error().message));
        REQUIRE(re.has_value());
        return *re;
    }
}

TEST_CASE("Regex: compiles with JIT, reports captures, min length and \\G use", "[text-regex]")
{
    const auto re = MustCompile("(\\d+)-(\\w+)");
    CHECK(re->Jitted());
    CHECK(re->CaptureCount() == 2u);
    CHECK(re->MinLength() == 3u);
    CHECK_FALSE(re->UsesStartAnchor());
    CHECK(MustCompile("\\Gabc")->UsesStartAnchor());
    CHECK_FALSE(MustCompile("abc", RegexOptions::NoJit)->Jitted());
}

TEST_CASE("Regex: a bad pattern is an error with the PCRE2 message and offset", "[text-regex]")
{
    const auto re = Regex::Compile("(abc");
    REQUIRE_FALSE(re.has_value());
    CHECK(re.error().message.find("missing closing parenthesis") != std::string::npos);
    CHECK(re.error().offset == 4u);
}

TEST_CASE("MatchScratch: match from an offset, groups, unset groups, no match", "[text-regex]")
{
    MatchScratch scratch(RegexLimits{});
    const auto re = MustCompile("(a)|(b)");
    REQUIRE(scratch.Match(*re, "xxb", 0) == MatchStatus::Match);
    std::size_t b = 0, e = 0;
    REQUIRE(scratch.Group(0, b, e)); CHECK(b == 2u); CHECK(e == 3u);
    CHECK_FALSE(scratch.Group(1, b, e));            // (a) did not participate
    REQUIRE(scratch.Group(2, b, e)); CHECK(b == 2u);
    CHECK_FALSE(scratch.Group(3, b, e));            // out of range
    CHECK(scratch.Match(*re, "xxb", 3) == MatchStatus::NoMatch);
    CHECK(scratch.Match(*re, "xxb", 9) == MatchStatus::NoMatch);   // past the end is a miss, never BADOFFSET
}

TEST_CASE("MatchScratch: lookbehind sees bytes before the start offset", "[text-regex]")
{
    MatchScratch scratch(RegexLimits{});
    const auto re = MustCompile("(?<=<)[a-z]+");
    REQUIRE(scratch.Match(*re, "<tag>", 1) == MatchStatus::Match);
    std::size_t b = 0, e = 0;
    REQUIRE(scratch.Group(0, b, e));
    CHECK(b == 1u); CHECK(e == 4u);
}

TEST_CASE("MatchScratch: NotEmpty refuses empty matches, NotEmptyAtStart only at the offset", "[text-regex]")
{
    MatchScratch scratch(RegexLimits{});
    const auto re = MustCompile("a*");
    std::size_t b = 0, e = 0;
    REQUIRE(scratch.Match(*re, "bba", 0, MatchFlags::NotEmptyAtStart) == MatchStatus::Match);
    REQUIRE(scratch.Group(0, b, e)); CHECK(b == 1u); CHECK(e == 1u);   // empty, but not at the start offset
    REQUIRE(scratch.Match(*re, "bba", 0, MatchFlags::NotEmpty) == MatchStatus::Match);
    REQUIRE(scratch.Group(0, b, e)); CHECK(b == 2u); CHECK(e == 3u);
}

TEST_CASE("MatchScratch: invalid UTF-8 never errors; an invalid byte never matches '.'", "[text-regex]")
{
    MatchScratch scratch(RegexLimits{});
    const auto re = MustCompile("y.", RegexOptions::Ucp);
    const std::string subject = std::string("y") + '\xE9' + " yz";
    REQUIRE(scratch.Match(*re, subject, 0) == MatchStatus::Match);
    std::size_t b = 0, e = 0;
    REQUIRE(scratch.Group(0, b, e));
    CHECK(b == 3u);
    // A start offset inside a multi-byte character is accepted under PCRE2_MATCH_INVALID_UTF.
    const auto letters = MustCompile("[a-z]+", RegexOptions::Ucp);
    REQUIRE(scratch.Match(*letters, "\xC3\xA9tab", 1) == MatchStatus::Match);
    REQUIRE(scratch.Group(0, b, e)); CHECK(b == 2u);
}

TEST_CASE("MatchScratch: UCP makes \\b Unicode-aware", "[text-regex]")
{
    MatchScratch scratch(RegexLimits{});
    CHECK(scratch.Match(*MustCompile("\\btrue\\b", RegexOptions::Ucp), "\xC3\xA9true", 0) == MatchStatus::NoMatch);
    CHECK(scratch.Match(*MustCompile("\\btrue\\b", RegexOptions::Ucp), "(true)", 0) == MatchStatus::Match);
}

TEST_CASE("MatchScratch: a catastrophic pattern hits the match limit instead of hanging", "[text-regex]")
{
    MatchScratch scratch(RegexLimits{ 10000, 0 });
    const auto jit = MustCompile("^(a+)+$");
    const auto interp = MustCompile("^(a+)+$", RegexOptions::NoJit);
    const std::string subject = std::string(40, 'a') + 'b';
    CHECK(scratch.Match(*jit, subject, 0) == MatchStatus::LimitHit);
    CHECK(scratch.Match(*interp, subject, 0) == MatchStatus::LimitHit);
    CHECK(scratch.LimitHits() == 2u);
    CHECK(scratch.LastErrorMessage().find("limit") != std::string::npos);
    scratch.SetLimits(RegexLimits{ 0, 0 });   // back to PCRE2's defaults
    CHECK(scratch.Limits().matchLimit == 0u);
}

TEST_CASE("MatchScratch: groups beyond the initial ovector grow it", "[text-regex]")
{
    MatchScratch scratch(RegexLimits{});
    std::string pattern;
    for (int i = 0; i < 40; ++i) pattern += "(x)";
    const auto re = MustCompile(pattern);
    REQUIRE(scratch.Match(*re, std::string(40, 'x'), 0) == MatchStatus::Match);
    std::size_t b = 0, e = 0;
    REQUIRE(scratch.Group(40, b, e));
    CHECK(b == 39u); CHECK(e == 40u);
}

TEST_CASE("Regex: one compiled pattern is shared read-only by two threads, each with its own scratch", "[text-regex]")
{
    const auto re = MustCompile("[0-9]+");
    std::vector<int> found(2, 0);
    auto work = [&](int slot) {
        MatchScratch scratch(RegexLimits{});
        const std::string subject = "a1b22c333d4444";
        for (int round = 0; round < 2000; ++round)
        {
            std::size_t pos = 0, b = 0, e = 0;
            int n = 0;
            while (scratch.Match(*re, subject, pos) == MatchStatus::Match && scratch.Group(0, b, e)) { ++n; pos = e; }
            found[static_cast<std::size_t>(slot)] += n;
        }
    };
    std::thread t0(work, 0), t1(work, 1);
    t0.join(); t1.join();
    CHECK(found[0] == 8000);
    CHECK(found[1] == 8000);
}

TEST_CASE("Regex: Code() is const, MaxLookbehind counts characters", "[text-regex]")
{
    static_assert(std::is_same_v<decltype(std::declval<const Regex&>().Code()), const pcre2_real_code_8*>);
    CHECK(MustCompile("(?<=abc)x")->MaxLookbehind() == 3u);
    CHECK(MustCompile("x")->MaxLookbehind() == 0u);
}

TEST_CASE("MatchScratch: NotBol/NotEol move the anchors; PartialHard reports a match running into the subject's end", "[text-regex]")
{
    MatchScratch scratch(RegexLimits{});
    CHECK(scratch.Match(*MustCompile("^ab"), "ab", 0, MatchFlags::NotBol) == MatchStatus::NoMatch);
    CHECK(scratch.Match(*MustCompile("ab$"), "ab", 0, MatchFlags::NotEol) == MatchStatus::NoMatch);
    CHECK(scratch.Match(*MustCompile("ab$"), "ab", 0) == MatchStatus::Match);
    CHECK(scratch.Match(*MustCompile("aaaa"), "bbaa", 0) == MatchStatus::NoMatch);
    REQUIRE(scratch.Match(*MustCompile("aaaa"), "bbaa", 0, MatchFlags::PartialHard) == MatchStatus::Partial);
    std::size_t b = 0, e = 0;
    REQUIRE(scratch.Group(0, b, e));
    CHECK(b == 2u); CHECK(e == 4u);                          // the partial match's start and the subject's end
    CHECK(scratch.Match(*MustCompile("aaaa"), "aaaa", 0, MatchFlags::PartialHard) == MatchStatus::Match);
}

TEST_CASE("MatchScratch: depthLimit reaches PCRE2 (interpreter, small limit -> LimitHit)", "[text-regex]")
{
    const auto re = MustCompile("^(?:a|b)+$", RegexOptions::NoJit);
    const std::string subject(5000, 'a');
    MatchScratch generous(RegexLimits{ 0, 0 });
    CHECK(generous.Match(*re, subject, 0) == MatchStatus::Match);
    MatchScratch tight(RegexLimits{ 0, 10 });
    CHECK(tight.Match(*re, subject, 0) == MatchStatus::LimitHit);
    CHECK(tight.LimitHits() == 1u);
}

TEST_CASE("Regex: the Multiline option makes ^ match right after an LF, and only then", "[text-regex]")
{
    MatchScratch scratch(RegexLimits{});
    const std::string subject = "a\nb";
    CHECK(scratch.Match(*MustCompile("^b"), subject, 0) == MatchStatus::NoMatch);
    REQUIRE(scratch.Match(*MustCompile("^b", RegexOptions::Multiline), subject, 0) == MatchStatus::Match);
    std::size_t b = 0, e = 0;
    REQUIRE(scratch.Group(0, b, e));
    CHECK(b == 2u); CHECK(e == 3u);
}
