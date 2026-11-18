// TE4-5 (spec s4.2, s9): the line-by-line path -- each line is the subject
// (^ $ exact), long lines in overlapping windows that report exactly what an
// unwindowed scan does, invalid UTF-8 searchable, limits reported not hung.
#include <catch2/catch_test_macros.hpp>
#include <rapidcheck.h>
#include <rapidcheck/catch.h>
#include <Arcane/Text/Core/TextSearch.hpp>
#include <algorithm>
#include <atomic>
#include <string>
#include <utility>
#include <vector>

using namespace Arcane::Text;
using Pairs = std::vector<std::pair<ByteOffset, ByteOffset>>;

namespace
{
    SearchLimits Lim(std::uint64_t window = 0)
    {
        SearchLimits l;
        l.regex.matchLimit = 10000000;
        l.regex.depthLimit = 100000;
        l.lineWindowBytes = window;
        l.multilineMaxBytes = 1u << 20;
        return l;
    }
    RopeSnapshot Snap(std::string_view text, std::uint64_t version = 1) { return RopeSnapshot{ Rope::FromUtf8(text), version }; }
    CompiledQuery Q(std::string text, bool regex = false)
    {
        SearchQuery q; q.text = std::move(text); q.regex = regex; q.caseSensitive = true;
        return TextSearch::Compile(q, "");
    }
    Pairs Ranges(const SearchResult& r)
    {
        Pairs out;
        for (const ByteRange& m : r.matches) out.emplace_back(m.begin, m.end);
        return out;
    }
}

TEST_CASE("TextSearch line path: plain matches across lines, in order, tagged with the snapshot's version", "[text-search]")
{
    const SearchResult r = TextSearch::Search(Snap("ab ab\nxab\n\nab", 7), Q("ab"), Lim());
    CHECK(r.status == SearchStatus::Complete);
    CHECK(r.version == 7);
    CHECK(Ranges(r) == Pairs{ { 0, 2 }, { 3, 5 }, { 7, 9 }, { 11, 13 } });
}

TEST_CASE("TextSearch line path: ^ and $ are the line's own start and end", "[text-search]")
{
    CHECK(Ranges(TextSearch::Search(Snap("ab\ncab\nab"), Q("^ab", true), Lim())) == Pairs{ { 0, 2 }, { 7, 9 } });
    CHECK(Ranges(TextSearch::Search(Snap("ab\ncab\nab"), Q("ab$", true), Lim())) == Pairs{ { 0, 2 }, { 4, 6 }, { 7, 9 } });
}

TEST_CASE("TextSearch line path: empty matches advance one code point; invalid bytes are searchable and never match '.'", "[text-search]")
{
    CHECK(Ranges(TextSearch::Search(Snap("a\xC3\xA9"), Q("x*", true), Lim())) == Pairs{ { 0, 0 }, { 1, 1 }, { 3, 3 } });
    CHECK(Ranges(TextSearch::Search(Snap("caf\xE9 caf"), Q("caf"), Lim())) == Pairs{ { 0, 3 }, { 5, 8 } });
    CHECK(TextSearch::Search(Snap("\xE9"), Q(".", true), Lim()).matches.empty());
}

TEST_CASE("TextSearch line path: after an empty match a longer match at the same offset still counts (pcre2demo's loop)", "[text-search]")
{
    // rev-2 4.6: stepping one code point past an empty match lost the "a" (Perl: "", "a", "").
    CHECK(Ranges(TextSearch::Search(Snap("a"), Q("x*|a", true), Lim())) == Pairs{ { 0, 0 }, { 0, 1 }, { 1, 1 } });
    CHECK(Ranges(TextSearch::Search(Snap("ba\nb"), Q("x*|a", true), Lim()))
          == Pairs{ { 0, 0 }, { 1, 1 }, { 1, 2 }, { 2, 2 }, { 3, 3 }, { 4, 4 } });
    SearchStatus st{};
    const auto next = TextSearch::FindNext(Snap("ab"), Q("x*", true), 1, true, false, Lim(), &st, nullptr, nullptr, true);
    REQUIRE(next.has_value());
    CHECK((next->begin == 2 && next->end == 2));                 // the empty match AT `from` is skipped
    const auto same = TextSearch::FindNext(Snap("ab"), Q("x*", true), 1, true, false, Lim(), &st);
    REQUIRE(same.has_value());
    CHECK((same->begin == 1 && same->end == 1));                 // without the flag it is the first hit
}

TEST_CASE("TextSearch line path: a match that crosses a window's end is carried into the next window, not lost", "[text-search]")
{
    // rev-2 4.1: with fixed overlapping windows this lost the match (it begins in window 1's report
    // range but runs past window 1's end, and window 2 starts after its begin).
    const RopeSnapshot s = Snap("bbbbbaaaab");
    CHECK(Ranges(TextSearch::Search(s, Q("aaaa"), Lim(8))) == Pairs{ { 5, 9 } });
    CHECK(Ranges(TextSearch::Search(s, Q("aaaa"), Lim(8))) == Ranges(TextSearch::Search(s, Q("aaaa"), Lim())));
    CHECK(Ranges(TextSearch::Search(s, Q("a+b", true), Lim(8))) == Pairs{ { 5, 10 } });   // greedy: never cut short
    // Empty matches across windows: the same set as one subject, nothing reported twice.
    const RopeSnapshot letters = Snap("abcdefghijklmnopqrstuvwxy");
    CHECK(Ranges(TextSearch::Search(letters, Q("x*|e", true), Lim(8))) == Ranges(TextSearch::Search(letters, Q("x*|e", true), Lim())));
    // Whole word needs the character after the window: "foo" at a window's end followed by "bar" is not a word.
    SearchQuery w; w.text = "foo"; w.caseSensitive = true; w.wholeWord = true;
    const CompiledQuery word = TextSearch::Compile(w, "");
    const RopeSnapshot fb = Snap("xxxxx foobar foo");
    CHECK(Ranges(TextSearch::Search(fb, word, Lim(9))) == Pairs{ { 13, 16 } });
}

TEST_CASE("TextSearch line path: a single match longer than the window is cut at the window's end (spec s5.2 known limit)", "[text-search]")
{
    const RopeSnapshot s = Snap(std::string(20, 'a'));
    CHECK(Ranges(TextSearch::Search(s, Q("a+", true), Lim())) == Pairs{ { 0, 20 } });
    CHECK(Ranges(TextSearch::Search(s, Q("a+", true), Lim(8))) == Pairs{ { 0, 8 }, { 8, 16 }, { 16, 20 } });
}

TEST_CASE("TextSearch line path: in-selection keeps only matches inside a scope range", "[text-search]")
{
    SearchQuery q; q.text = "ab"; q.caseSensitive = true; q.scope = { { 3, 9 } };
    CHECK(Ranges(TextSearch::Search(Snap("ab ab\nxab\n\nab"), TextSearch::Compile(q, ""), Lim())) == Pairs{ { 3, 5 }, { 7, 9 } });
    q.scope = { { 3, 8 } };                                     // 7..9 straddles the scope's end
    CHECK(Ranges(TextSearch::Search(Snap("ab ab\nxab\n\nab"), TextSearch::Compile(q, ""), Lim())) == Pairs{ { 3, 5 } });
}

TEST_CASE("TextSearch: SearchRows covers only the visible rows; FindNext wraps both ways", "[text-search]")
{
    const RopeSnapshot s = Snap("ab ab\nxab\n\nab");
    CHECK(Ranges(TextSearch::SearchRows(s, Q("ab"), 1, 2, Lim())) == Pairs{ { 7, 9 } });
    SearchStatus st{};
    auto f = TextSearch::FindNext(s, Q("ab"), 4, true, true, Lim(), &st);
    REQUIRE(f.has_value());
    CHECK((f->begin == 7 && f->end == 9));
    f = TextSearch::FindNext(s, Q("ab"), 12, true, true, Lim(), &st);
    REQUIRE(f.has_value());
    CHECK(f->begin == 0);                                        // wrapped to the top
    CHECK_FALSE(TextSearch::FindNext(s, Q("ab"), 12, true, false, Lim(), &st).has_value());
    f = TextSearch::FindNext(s, Q("ab"), 7, false, true, Lim(), &st);
    REQUIRE(f.has_value());
    CHECK(f->begin == 3);                                        // the last match beginning before 7
    f = TextSearch::FindNext(s, Q("ab"), 0, false, true, Lim(), &st);
    REQUIRE(f.has_value());
    CHECK(f->begin == 11);                                       // wrapped to the bottom
    CHECK(st == SearchStatus::Complete);
}

TEST_CASE("TextSearch line path: a catastrophic pattern hits the match limit and says where; caps and cancel are reported", "[text-search]")
{
    SearchLimits tight = Lim();
    tight.regex.matchLimit = 1000;
    const SearchResult r = TextSearch::Search(Snap("ok\naaaaaaaaaaaaaaaaaaaaaaaaaaaaaab"), Q("(a+)+$", true), tight);
    CHECK(r.status == SearchStatus::MatchLimitHit);
    CHECK(r.message.find("editor.text.regexMatchLimit") != std::string::npos);
    CHECK(r.message.find("line 2") != std::string::npos);
    SearchLimits capped = Lim();
    capped.maxMatches = 2;
    const SearchResult c = TextSearch::Search(Snap("a a a a"), Q("a"), capped);
    CHECK(c.status == SearchStatus::MaxMatchesHit);
    CHECK(c.matches.size() == 2);
    const std::atomic<bool> cancel{ true };
    CHECK(TextSearch::Search(Snap("a\na"), Q("a"), Lim(), &cancel).status == SearchStatus::Cancelled);
    CHECK(TextSearch::Search(Snap("a"), Q(""), Lim()).status == SearchStatus::EmptyQuery);
    CHECK(TextSearch::Search(Snap("a"), Q("(", true), Lim()).status == SearchStatus::InvalidPattern);
}

TEST_CASE("TextSearch line path: windowed long lines report exactly the unwindowed matches (property)", "[text-search]")
{
    rc::prop("windows of 8..32 bytes == one subject per line", [] {
        const std::string text = *rc::gen::container<std::string>(rc::gen::element('a', 'b', 'a', 'b', '\n'));
        const int patternLength = *rc::gen::inRange(1, 4);
        const std::string pattern = *rc::gen::container<std::string>(static_cast<std::size_t>(patternLength), rc::gen::element('a', 'b'));
        const std::uint64_t window = static_cast<std::uint64_t>(*rc::gen::inRange(8, 33));
        // The model: leftmost non-overlapping occurrences, per line.
        Pairs model;
        std::size_t lineStart = 0;
        for (;;)
        {
            const std::size_t nl = text.find('\n', lineStart);
            const std::size_t lineEnd = nl == std::string::npos ? text.size() : nl;
            const std::string_view line(text.data() + lineStart, lineEnd - lineStart);
            for (std::size_t p = line.find(pattern); p != std::string_view::npos; p = line.find(pattern, p + pattern.size()))
                model.emplace_back(lineStart + p, lineStart + p + pattern.size());
            if (nl == std::string::npos) break;
            lineStart = nl + 1;
        }
        const RopeSnapshot s = Snap(text);
        RC_ASSERT(Ranges(TextSearch::Search(s, Q(pattern), Lim())) == model);
        RC_ASSERT(Ranges(TextSearch::Search(s, Q(pattern), Lim(window))) == model);
    });
}

TEST_CASE("TextSearch line path: a window end inside a code point snaps back to its start (TE4-5 fix round 1, I1)", "[text-search]")
{
    // PCRE2's invalid-UTF fragmenting drops a hard partial that ends inside a code point, so a
    // window cut through U+00E9 (C3 A9) or U+4E2D (E4 B8 AD) lost the match across it.
    const RopeSnapshot two = Snap("aaaaaaa\xC3\xA9" "b");                 // window 8 ends between C3 and A9
    CHECK(Ranges(TextSearch::Search(two, Q("\xC3\xA9" "b"), Lim(8))) == Pairs{ { 7, 10 } });
    const RopeSnapshot three = Snap("aaaaaa\xE4\xB8\xAD" "b");            // window 8 ends between B8 and AD
    CHECK(Ranges(TextSearch::Search(three, Q("\xE4\xB8\xAD" "b"), Lim(8))) == Pairs{ { 6, 10 } });
    CHECK(Ranges(TextSearch::Search(three, Q("\xE4\xB8\xAD" "b"), Lim(7))) == Pairs{ { 6, 10 } });   // ends between E4 and B8
}

TEST_CASE("TextSearch line path: a cut ends with its own attempt -- short matches past it stay exact (TE4-5 fix round 1, I2)", "[text-search]")
{
    // The Partial at 0 (a.*z runs to the window's end) starts in the first half: it is cut, and
    // only that attempt drops PartialHard. "1x" crossing the window's end is still carried.
    const RopeSnapshot s = Snap("a111111x");
    CHECK(Ranges(TextSearch::Search(s, Q("a.*z|a|1x", true), Lim(7))) == Pairs{ { 0, 1 }, { 6, 8 } });
    CHECK(Ranges(TextSearch::Search(s, Q("a.*z|a|1x", true), Lim(7))) == Ranges(TextSearch::Search(s, Q("a.*z|a|1x", true), Lim())));
    // An end assertion at a window's end is not the line's end: no false positive after a cut.
    CHECK(TextSearch::Search(s, Q("a.*z|1\\z", true), Lim(7)).matches.empty());
    CHECK(TextSearch::Search(s, Q("a.*z|1$", true), Lim(7)).matches.empty());
}

TEST_CASE("TextSearch line path: whole word's lookbehind sees the character before a window's start", "[text-search]")
{
    SearchQuery w; w.text = "foo"; w.caseSensitive = true; w.wholeWord = true;
    const CompiledQuery word = TextSearch::Compile(w, "");
    CHECK(TextSearch::Search(Snap("aaaaaaaafoo"), word, Lim(8)).matches.empty());            // window 2 starts on "foo"
    CHECK(TextSearch::Search(Snap("aaaaaa\xC3\xA9" "foo"), word, Lim(8)).matches.empty());   // U+00E9 is a word character
    CHECK(Ranges(TextSearch::Search(Snap("aaaaaaa foo"), word, Lim(8))) == Pairs{ { 8, 11 } });
}

TEST_CASE("TextSearch: SearchRows stops at its last row; cancellation is checked per window", "[text-search]")
{
    SearchLimits tight = Lim();
    tight.regex.matchLimit = 1000;
    const RopeSnapshot s = Snap("ab\naaaaaaaaaaaaaaaaaaaaaaaaaaaaaab");
    const SearchResult rows = TextSearch::SearchRows(s, Q("(a+)+$", true), 0, 0, tight);    // row 1 would hit the limit
    CHECK(rows.status == SearchStatus::Complete);
    CHECK(rows.matches.empty());
    std::atomic<bool> cancel{ false };
    std::size_t hits = 0;
    const SearchStatus st = TextSearch::ForEachMatch(Snap("a   a   a   a   a"), Q("a"), { 0, 18 }, Lim(4), &cancel, [&](const SearchHit&)
    {
        ++hits;
        cancel = true;                                           // one long line: the next window sees it
        return true;
    }, nullptr);
    CHECK(st == SearchStatus::Cancelled);
    CHECK(hits == 1);
}

TEST_CASE("TextSearch line path: multibyte text, alternations and odd windows report exactly the unwindowed matches (property)", "[text-search]")
{
    rc::prop("windows >= 2 x the longest match + 6 == one subject per line", [] {
        const std::vector<std::string> textChars{ "a", "b", " ", "\n", "\xC3\xA9", "\xE4\xB8\xAD", "\xF0\x9D\x84\x9E" };
        const std::vector<std::string> patternChars{ "a", "b", "\xC3\xA9", "\xE4\xB8\xAD", "\xF0\x9D\x84\x9E", "." };
        std::string text;
        for (const std::string& c : *rc::gen::container<std::vector<std::string>>(rc::gen::elementOf(textChars))) text += c;
        const int branches = *rc::gen::inRange(1, 4);
        // A never-completing first branch ('q' is not in the text) makes windows end in a Partial and
        // cut, so windowed == unwindowed is checked through the cut path too.
        std::string pattern = *rc::gen::arbitrary<bool>() ? "a.*q|" : "";
        std::uint64_t longest = 0;                                   // bytes: '.' is up to 4
        for (int b = 0; b < branches; ++b)
        {
            const int chars = *rc::gen::inRange(1, 4);
            std::uint64_t bytes = 0;
            if (b > 0) pattern += '|';
            for (int i = 0; i < chars; ++i)
            {
                const std::string c = *rc::gen::elementOf(patternChars);
                pattern += c;
                bytes += c == "." ? 4 : c.size();
            }
            longest = std::max(longest, bytes);
        }
        const std::uint64_t window = 2 * longest + 6 + static_cast<std::uint64_t>(*rc::gen::inRange(0, 35));
        const RopeSnapshot s = Snap(text);
        RC_ASSERT(Ranges(TextSearch::Search(s, Q(pattern, true), Lim(window))) == Ranges(TextSearch::Search(s, Q(pattern, true), Lim())));
    });
}

TEST_CASE("TextSearch line path: in-selection clips the subject -- an overlapping match outside the scope never hides one inside", "[text-search]")
{
    SearchQuery q; q.text = "a{3}"; q.regex = true; q.caseSensitive = true; q.scope = { { 5, 10 } };
    const CompiledQuery c = TextSearch::Compile(q, "");
    const RopeSnapshot s = Snap("aaaaaaaaaaaa");
    CHECK(Ranges(TextSearch::Search(s, c, Lim())) == Pairs{ { 5, 8 } });
    CHECK(Ranges(TextSearch::Search(s, c, Lim(4))) == Pairs{ { 5, 8 } });
}

TEST_CASE("TextSearch line path: a never-completing pattern over a long line stays linear (no Partial mode after a cut)", "[text-search]")
{
    // a.*z over 200 KB of a's at 64 KB windows: staying PartialHard after the cut re-ran a.* to each
    // window's end from every start (quadratic, minutes); the cut's rest runs with PCRE2's fast fails.
    const RopeSnapshot s = Snap(std::string(200 * 1024, 'a'));
    const SearchResult r = TextSearch::Search(s, Q("a.*z", true), Lim(64 * 1024));
    CHECK(r.status == SearchStatus::Complete);
    CHECK(r.matches.empty());
}
