// TE4-6 (spec s4.2): patterns that can span lines run on a materialized copy,
// with ^/$ at every line (PCRE2_MULTILINE), refused above multilineMaxBytes.
#include <catch2/catch_test_macros.hpp>
#include <Arcane/Text/Core/TextSearch.hpp>
#include <string>
#include <utility>
#include <vector>

using namespace Arcane::Text;
using Pairs = std::vector<std::pair<ByteOffset, ByteOffset>>;

namespace
{
    SearchLimits Lim(std::uint64_t multilineMax = 1u << 20)
    {
        SearchLimits l;
        l.regex.matchLimit = 10000000;
        l.regex.depthLimit = 100000;
        l.multilineMaxBytes = multilineMax;
        return l;
    }
    RopeSnapshot Snap(std::string_view text) { return RopeSnapshot{ Rope::FromUtf8(text), 3 }; }
    CompiledQuery Q(std::string text, bool regex = true, bool forced = false)
    {
        SearchQuery q; q.text = std::move(text); q.regex = regex; q.caseSensitive = true; q.forceMultiline = forced;
        return TextSearch::Compile(q, "");
    }
    Pairs Ranges(const SearchResult& r)
    {
        Pairs out;
        for (const ByteRange& m : r.matches) out.emplace_back(m.begin, m.end);
        return out;
    }
}

TEST_CASE("TextSearch multi-line: a match may span a line break", "[text-search]")
{
    CHECK(Ranges(TextSearch::Search(Snap("xa\nby\na\nb"), Q("a\\nb"), Lim())) == Pairs{ { 1, 4 }, { 6, 9 } });
    CHECK(Ranges(TextSearch::Search(Snap("xa\nby"), Q("(?s)a.b"), Lim())) == Pairs{ { 1, 4 } });
    CHECK(Ranges(TextSearch::Search(Snap("xa\nby"), Q("a\nb", false), Lim())) == Pairs{ { 1, 4 } });   // a pasted multi-line selection
}

TEST_CASE("TextSearch multi-line: ^ and $ still mean line start and end (PCRE2_MULTILINE)", "[text-search]")
{
    CHECK(Ranges(TextSearch::Search(Snap("ab\nb\nb"), Q("^b(\\n|$)"), Lim())) == Pairs{ { 3, 5 }, { 5, 6 } });
}

TEST_CASE("TextSearch multi-line: empty matches follow pcre2demo's loop too", "[text-search]")
{
    // rev-2 4.6: "", "a\n" at offset 0, then the empty matches after it -- nothing lost, nothing twice.
    CHECK(Ranges(TextSearch::Search(Snap("a\nb"), Q("x*|a\\n"), Lim())) == Pairs{ { 0, 0 }, { 0, 2 }, { 2, 2 }, { 3, 3 } });
}

TEST_CASE("TextSearch multi-line: forced routing returns what the line path returns", "[text-search]")
{
    const RopeSnapshot s = Snap("ab ab\nxab\n\nab");
    CHECK(Ranges(TextSearch::Search(s, Q("ab", false, true), Lim())) == Ranges(TextSearch::Search(s, Q("ab", false), Lim())));
    SearchStatus st{};
    const auto prev = TextSearch::FindNext(s, Q("ab", false, true), 7, false, true, Lim(), &st);
    REQUIRE(prev.has_value());
    CHECK(prev->begin == 3);
}

TEST_CASE("TextSearch multi-line: a file above the limit is refused with a message naming the setting", "[text-search]")
{
    const SearchResult r = TextSearch::Search(Snap("0123456789\nabc"), Q("a\\nb"), Lim(8));
    CHECK(r.status == SearchStatus::TooLargeForMultiline);
    CHECK(r.matches.empty());
    CHECK(r.message.find("editor.text.multilineSearchMaxMB") != std::string::npos);
    CHECK(TextSearch::SearchRows(Snap("a\nb"), Q("a\\nb"), 0, 1, Lim()).status == SearchStatus::Deferred);
}

TEST_CASE("TextSearch multi-line: a catastrophic pattern hits the match limit on the multi-line path too", "[text-search]")
{
    SearchLimits tight = Lim();
    tight.regex.matchLimit = 1000;
    const SearchResult r = TextSearch::Search(Snap("ok\naaaaaaaaaaaaaaaaaaaaaaaaaaaaab\n"), Q("(a+)+\\n"), tight);
    CHECK(r.status == SearchStatus::MatchLimitHit);
    CHECK(r.message.find("editor.text.regexMatchLimit") != std::string::npos);
}
