// TE4-4 (spec s4.2, s5.2): find queries compile once on the PCRE2 wrapper --
// plain text is escaped, case and whole word are flags, a pattern that can
// match a line break is routed to the multi-line path.
#include <catch2/catch_test_macros.hpp>
#include <Arcane/Text/Core/TextSearch.hpp>
#include <string>
#include <string_view>

using namespace Arcane::Text;

namespace
{
    RegexLimits Limits() { RegexLimits l; l.matchLimit = 1000000; l.depthLimit = 100000; return l; }
    SearchQuery Q(std::string text, bool regex = false, bool caseSensitive = false, bool wholeWord = false)
    {
        SearchQuery q; q.text = std::move(text); q.regex = regex; q.caseSensitive = caseSensitive; q.wholeWord = wholeWord;
        return q;
    }
    bool Matches(const CompiledQuery& q, std::string_view subject, std::size_t* at = nullptr)
    {
        MatchScratch m(Limits());
        if (m.Match(*q.regex, subject, 0) != MatchStatus::Match) return false;
        std::size_t b = 0, e = 0;
        if (at && m.Group(0, b, e)) *at = b;
        return true;
    }
}

TEST_CASE("TextSearch: a plain query is escaped, so metacharacters match themselves", "[text-search]")
{
    CHECK(TextSearch::EscapeLiteral("a.b*c(d)[e]{f}|g?h+i^j$k\\l") == "a\\.b\\*c\\(d\\)\\[e\\]\\{f\\}\\|g\\?h\\+i\\^j\\$k\\\\l");
    const CompiledQuery q = TextSearch::Compile(Q("a.b"), "");
    REQUIRE(q.Valid());
    CHECK(q.error.empty());
    CHECK(Matches(q, "xa.b"));
    CHECK_FALSE(Matches(q, "axb"));
    CHECK_FALSE(q.multiline);
}

TEST_CASE("TextSearch: case sensitivity is a compile flag for plain and regex queries", "[text-search]")
{
    CHECK(Matches(TextSearch::Compile(Q("Foo"), ""), "foo"));
    const CompiledQuery cs = TextSearch::Compile(Q("Foo", false, true), "");
    CHECK_FALSE(Matches(cs, "foo"));
    CHECK(Matches(cs, "Foo"));
    CHECK(Matches(TextSearch::Compile(Q("F.O", true), ""), "fxo"));
    CHECK_FALSE(Matches(TextSearch::Compile(Q("F.O", true, true), ""), "fxo"));
}

TEST_CASE("TextSearch: whole word uses the grammar's word class plus non-ASCII letters and digits", "[text-search]")
{
    const CompiledQuery q = TextSearch::Compile(Q("foo", false, true, true), "A-Za-z0-9_");
    REQUIRE(q.Valid());
    std::size_t at = 0;
    CHECK_FALSE(Matches(q, "foobar"));
    CHECK_FALSE(Matches(q, "_foo"));
    CHECK(Matches(q, "(foo)", &at));
    CHECK(at == 1);
    CHECK_FALSE(Matches(q, "\xC3\xA9" "foo"));                  // an e-acute before it is a word character
    CHECK(Matches(q, "foo-bar"));                                // '-' is not a word character here...
    const CompiledQuery dash = TextSearch::Compile(Q("foo", false, true, true), "A-Za-z0-9_\\-");
    CHECK_FALSE(Matches(dash, "foo-bar"));                       // ...but is in a grammar that says so
    const CompiledQuery alt = TextSearch::Compile(Q("a|b", true, true, true), "");
    CHECK_FALSE(Matches(alt, "ab"));                             // the boundary wraps the whole alternation
    CHECK(Matches(alt, "a b"));
    CHECK(TextSearch::WordClass("") == "(?:[A-Za-z0-9_]|[\\p{L}\\p{N}])");
}

TEST_CASE("TextSearch: whole word compiles for every shipped wordChars shape, a '-' first or last included", "[text-search]")
{
    // rev-2 4.2: "[" + chars + "\p{L}\p{N}]" was an invalid range ("_-\p{L}") for the
    // INI / TOML / YAML / XML / shell grammars, whose wordChars end in '-'.
    for (std::string_view chars : { "A-Za-z0-9_-", "A-Za-z0-9_.-", "A-Za-z0-9_:.-", "-A-Za-z0-9_", "A-Za-z0-9_\\-" })
    {
        INFO(chars);
        const CompiledQuery q = TextSearch::Compile(Q("foo", false, true, true), chars);
        REQUIRE(q.Valid());
        CHECK(q.error.empty());
        CHECK_FALSE(Matches(q, "foo-bar"));                      // '-' is a word character in all of them
        CHECK_FALSE(Matches(q, "\xC3\xA9" "foo"));               // non-ASCII letters still are
        CHECK(Matches(q, "(foo)"));
    }
}

TEST_CASE("TextSearch: a pattern that can match a line break takes the multi-line path", "[text-search]")
{
    for (std::string_view p : { "a\\nb", "\\r", "\\R", "x\\x0Ay", "\\x{a}", "\\x{000D}", "\\cJ", "\\012", "(?s)a.b", "(?is:a.b)", "a\nb" })
    {
        INFO(p);
        CHECK(TextSearch::PatternNeedsMultiline(p));
    }
    for (std::string_view p : { "a\\\\nb", "\\s+", "[^a]+", "(?i)a.b", "(?-s)a.b", "\\x41", "\\N", "abc" })
    {
        INFO(p);
        CHECK_FALSE(TextSearch::PatternNeedsMultiline(p));
    }
    CHECK(TextSearch::Compile(Q("a\\nb", true), "").multiline);
    CHECK_FALSE(TextSearch::Compile(Q("a\\nb"), "").multiline);   // plain text: a backslash and an n
    CHECK(TextSearch::Compile(Q("a\nb"), "").multiline);          // plain text with a real line break (a pasted selection)
    SearchQuery forced = Q("abc");
    forced.forceMultiline = true;                                 // vim \_s / \%^ (TE5c)
    CHECK(TextSearch::Compile(forced, "").multiline);
}

TEST_CASE("TextSearch: an empty query is invalid without an error; a bad pattern carries the engine's error", "[text-search]")
{
    const CompiledQuery empty = TextSearch::Compile(Q(""), "");
    CHECK_FALSE(empty.Valid());
    CHECK(empty.error.empty());
    const CompiledQuery bad = TextSearch::Compile(Q("(", true), "");
    CHECK_FALSE(bad.Valid());
    CHECK_FALSE(bad.error.empty());
}

TEST_CASE("TextSearch: the in-selection scope is sorted, merged, and empty ranges are dropped", "[text-search]")
{
    SearchQuery q = Q("x");
    q.scope = { { 10, 20 }, { 0, 5 }, { 4, 8 }, { 30, 30 }, { 20, 22 } };
    const CompiledQuery c = TextSearch::Compile(q, "");
    REQUIRE(c.scope.size() == 2);
    CHECK((c.scope[0].begin == 0 && c.scope[0].end == 8));
    CHECK((c.scope[1].begin == 10 && c.scope[1].end == 22));
}
