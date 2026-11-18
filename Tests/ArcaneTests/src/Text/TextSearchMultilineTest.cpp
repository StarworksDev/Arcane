// TE4-6 (spec s4.2): patterns that can span lines run on a materialized copy,
// with ^/$ at every line (PCRE2_MULTILINE), refused above multilineMaxBytes.
#include <catch2/catch_test_macros.hpp>
#include <Arcane/Text/Core/TextSearch.hpp>
#include <atomic>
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
    CHECK(r.message.find("8 bytes") != std::string::npos);        // a sub-MB limit is not printed as "0 MB"
    CHECK(r.message.find("0 MB") == std::string::npos);
    CHECK(TextSearch::SearchRows(Snap("a\nb"), Q("a\\nb"), 0, 1, Lim()).status == SearchStatus::Deferred);
}

TEST_CASE("TextSearch multi-line: a catastrophic pattern hits the match limit on the multi-line path too", "[text-search]")
{
    SearchLimits tight = Lim();
    tight.regex.matchLimit = 1000;
    const SearchResult r = TextSearch::Search(Snap("ok\naaaaaaaaaaaaaaaaaaaaaaaaaaaaab\n"), Q("(a+)+\\n"), tight);
    CHECK(r.status == SearchStatus::MatchLimitHit);
    CHECK(r.message.find("editor.text.regexMatchLimit") != std::string::npos);
    CHECK(r.message.find("on line 1.") != std::string::npos);   // the line the failing attempt began on (the search's start)
}

TEST_CASE("TextSearch multi-line: scope ranges are scanned one by one (a match overlapping the scope's start does not hide the in-scope one)", "[text-search]")
{
    const RopeSnapshot s = Snap("aaaaaaaaaaaa");
    CompiledQuery q = Q("a{3}", true, true);
    q.scope = { { 5, 10 } };
    CHECK(Ranges(TextSearch::Search(s, q, Lim())) == Pairs{ { 5, 8 } });   // no match past the scope's end either
    CompiledQuery two = Q("a\nb");
    const RopeSnapshot t = Snap("a\nb a\nb a\nb");
    two.scope = { { 0, 3 }, { 8, 11 } };
    CHECK(Ranges(TextSearch::Search(t, two, Lim())) == Pairs{ { 0, 3 }, { 8, 11 } });
}

TEST_CASE("TextSearch multi-line: a window starting past a scope range reports no match before the window", "[text-search]")
{
    const RopeSnapshot t = Snap("a\nb a\nb a\nb");
    CompiledQuery q = Q("x*|a\n");
    q.scope = { { 0, 3 }, { 8, 11 } };
    Pairs got;
    TextSearch::ForEachMatch(t, q, { 5, 100 }, Lim(), nullptr, [&](const SearchHit& h) { got.emplace_back(h.range.begin, h.range.end); return true; }, nullptr);
    REQUIRE_FALSE(got.empty());
    for (const auto& g : got) CHECK(g.first >= 5);                       // the empty match at the first range's end (3) must not leak
}

TEST_CASE("TextSearch multi-line: a window limits the scan and rows are reported", "[text-search]")
{
    const RopeSnapshot s = Snap("a\nb\na\nb\na\nb");
    std::vector<std::uint32_t> rows;
    const SearchStatus st = TextSearch::ForEachMatch(s, Q("a\nb"), { 4, 100 }, Lim(), nullptr, [&](const SearchHit& h) { rows.push_back(h.row); return true; }, nullptr);
    CHECK(st == SearchStatus::Complete);
    CHECK(rows == std::vector<std::uint32_t>{ 2, 4 });
    rows.clear();
    TextSearch::ForEachMatch(s, Q("a\nb"), { 0, 3 }, Lim(), nullptr, [&](const SearchHit& h) { rows.push_back(h.row); return true; }, nullptr);
    CHECK(rows == std::vector<std::uint32_t>{ 0 });
}

TEST_CASE("TextSearch multi-line: a cancelled search returns Cancelled", "[text-search]")
{
    std::atomic<bool> cancel{ true };
    CHECK(TextSearch::Search(Snap("a\nb"), Q("a\nb"), Lim(), &cancel).status == SearchStatus::Cancelled);
}
