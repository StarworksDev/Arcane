#include <catch2/catch_test_macros.hpp>

#include "Helpers/TextGrammarFixtures.hpp"
#include "Helpers/TextHighlightFixtures.hpp"
#include <Arcane/Text/Syntax/Brackets.hpp>

#include <memory>
#include <string>

using namespace Arcane::Text;
using namespace Arcane::Test;

namespace
{
    struct Doc
    {
        ScopeTable scopes;
        GrammarSnapshot g = CompileTestGrammar(kBlockyGrammar, scopes);
        Rope rope;
        std::vector<LineTokens> tokens;
        // `tokenCap` is the long-line cap the tokens were made under (0 = none).
        explicit Doc(std::string_view text, std::uint32_t tokenCap = 0) : rope(Rope::FromUtf8(text)), tokens(FullTokenize(rope, *g, tokenCap)) {}
        TokenLookup Lookup() const
        {
            return [this](std::uint32_t row) -> const LineTokens* { return row < tokens.size() ? &tokens[row] : nullptr; };
        }
        ByteOffset At(std::string_view needle, std::size_t nth = 1) const
        {
            const std::string s = rope.ToString();
            std::size_t p = std::string::npos;
            for (std::size_t i = 0; i < nth; ++i) p = s.find(needle, p == std::string::npos ? 0 : p + 1);
            REQUIRE(p != std::string::npos);
            return p;
        }
    };
}

TEST_CASE("Brackets: the match skips brackets inside strings and comments", "[text-brackets]")
{
    Doc d(R"(fn f(a, "(", b) { x(1) /* } */ })");
    const auto close = FindMatchingBracket(d.rope, d.At("("), d.g->Rules(), d.Lookup(), 100, 0);
    REQUIRE(close.has_value());
    CHECK(*close == d.At(")"));                        // byte 14: the "(" inside the string (byte 9) is skipped
    const auto brace = FindMatchingBracket(d.rope, d.At("{"), d.g->Rules(), d.Lookup(), 100, 0);
    REQUIRE(brace.has_value());
    CHECK(*brace == d.At("}", 2));                     // not the } in the comment
    CHECK(FindMatchingBracket(d.rope, *brace, d.g->Rules(), d.Lookup(), 100, 0) == d.At("{"));   // backwards too
    CHECK_FALSE(FindMatchingBracket(d.rope, d.At("(", 2), d.g->Rules(), d.Lookup(), 100, 0).has_value());   // in a string
    CHECK_FALSE(FindMatchingBracket(d.rope, d.At("a"), d.g->Rules(), d.Lookup(), 100, 0).has_value());     // not a bracket
}

TEST_CASE("Brackets: the enclosing pair of a cursor, across lines", "[text-brackets]")
{
    Doc d("fn f() {\n  x(1, 2)\n  y\n}");
    const auto inner = FindEnclosingBrackets(d.rope, d.At("1"), d.g->Rules(), d.Lookup(), 100, 0);
    REQUIRE(inner.has_value());
    CHECK(inner->open == d.At("(", 2));
    CHECK(inner->close == d.At(")", 2));
    const auto outer = FindEnclosingBrackets(d.rope, d.At("y"), d.g->Rules(), d.Lookup(), 100, 0);
    REQUIRE(outer.has_value());
    CHECK(outer->open == d.At("{"));
    CHECK(outer->close == d.At("}"));
    CHECK_FALSE(FindEnclosingBrackets(d.rope, d.At("fn"), d.g->Rules(), d.Lookup(), 100, 0).has_value());
    CHECK_FALSE(FindEnclosingBrackets(d.rope, d.At("(") + 2, d.g->Rules(), d.Lookup(), 100, 0).has_value());   // after "()"
}

TEST_CASE("Brackets: maxLines and maxLineBytes bound the search", "[text-brackets]")
{
    std::string text = "{\n";
    for (int i = 0; i < 10; ++i) text += "a\n";
    text += "}";
    Doc d(text);
    CHECK_FALSE(FindMatchingBracket(d.rope, d.At("{"), d.g->Rules(), d.Lookup(), 5, 0).has_value());
    CHECK(FindMatchingBracket(d.rope, d.At("{"), d.g->Rules(), d.Lookup(), 20, 0) == d.At("}"));
    Doc wide("(" + std::string(100, 'a') + ")");
    CHECK_FALSE(FindMatchingBracket(wide.rope, 0, wide.g->Rules(), wide.Lookup(), 5, 50).has_value());   // ')' is past the cap
    CHECK(FindMatchingBracket(wide.rope, 0, wide.g->Rules(), wide.Lookup(), 5, 0) == 101u);
}

TEST_CASE("Brackets: a bracket inside an object key is not a bracket", "[text-brackets]")
{
    Doc d(R"({"a}":1})");   // the key run is entity.name.key.blocky, flagged kRunString (TE3-4)
    CHECK(FindMatchingBracket(d.rope, d.At("{"), d.g->Rules(), d.Lookup(), 10, 0) == d.At("}", 2));   // byte 7, not the key's byte 3
    CHECK_FALSE(FindMatchingBracket(d.rope, d.At("}"), d.g->Rules(), d.Lookup(), 10, 0).has_value()); // the key's '}' is text
    const auto pair = FindEnclosingBrackets(d.rope, d.At("1"), d.g->Rules(), d.Lookup(), 10, 0);
    REQUIRE(pair.has_value());
    CHECK(pair->open == d.At("{"));
    CHECK(pair->close == d.At("}", 2));
}

TEST_CASE("Brackets: rows without tokens are treated as code", "[text-brackets]")
{
    Doc d(R"(f("(") ))");
    const TokenLookup none = [](std::uint32_t) -> const LineTokens* { return nullptr; };
    CHECK(FindMatchingBracket(d.rope, d.At("("), d.g->Rules(), none, 10, 0) == d.At(")", 2));   // the string's ( now counts: byte 7, not 5
    CHECK(IsCodeAt(nullptr, 3));
}

// ---- Carry (ledger 594): bytes at/past the long-line cap are scope 0/kRunNone by design -- their true
// scope is unknown, so they are never brackets and no match is made across them.

TEST_CASE("Brackets: a capped line's tail is unknown -- no match crosses it, in either direction", "[text-brackets]")
{
    const std::string capped = "x(1)" + std::string(100, 'a') + ")";   // 105 bytes; the cap below is 50
    Doc d("{\n" + capped + "\n}", 50);
    REQUIRE(d.tokens[1].capped);
    // Forward from '{' and backward from '}' both have to pass row 1's unknown tail (bytes 50..104).
    CHECK_FALSE(FindMatchingBracket(d.rope, d.At("{"), d.g->Rules(), d.Lookup(), 10, 50).has_value());
    CHECK_FALSE(FindMatchingBracket(d.rope, d.At("}"), d.g->Rules(), d.Lookup(), 10, 50).has_value());
    // Inside the known part of the capped row a pair still matches.
    CHECK(FindMatchingBracket(d.rope, d.At("("), d.g->Rules(), d.Lookup(), 10, 50) == d.At(")"));
    CHECK(FindMatchingBracket(d.rope, d.At(")"), d.g->Rules(), d.Lookup(), 10, 50) == d.At("("));
    // The ')' past the cap is no bracket at all.
    CHECK_FALSE(FindMatchingBracket(d.rope, d.At(")", 2), d.g->Rules(), d.Lookup(), 10, 50).has_value());
    // Without a cap the same text matches across lines.
    Doc open("{\n" + capped + "\n}");
    CHECK(FindMatchingBracket(open.rope, open.At("{"), open.g->Rules(), open.Lookup(), 10, 0) == open.At("}"));
}

TEST_CASE("Brackets: no enclosing pair is reported across a capped line's unknown tail", "[text-brackets]")
{
    const std::string capped = "x(1)" + std::string(100, 'a');      // 104 bytes; the cap below is 50
    Doc d("{\n" + capped + "\n  y\n}", 50);
    REQUIRE(d.tokens[1].capped);
    // The cursor on row 2: the '{' on row 0 is behind row 1's unknown tail.
    CHECK_FALSE(FindEnclosingBrackets(d.rope, d.At("y"), d.g->Rules(), d.Lookup(), 10, 50).has_value());
    // The cursor inside the known part of the capped row: its own pair is found...
    const auto inner = FindEnclosingBrackets(d.rope, d.At("1"), d.g->Rules(), d.Lookup(), 10, 50);
    REQUIRE(inner.has_value());
    CHECK(inner->open == d.At("("));
    CHECK(inner->close == d.At(")"));
    // ...but not the '{' whose '}' lies past the tail.
    CHECK_FALSE(FindEnclosingBrackets(d.rope, d.At("(") + 4, d.g->Rules(), d.Lookup(), 10, 50).has_value());
    // The cursor in the tail itself.
    CHECK_FALSE(FindEnclosingBrackets(d.rope, d.rope.LineStart(1) + 80, d.g->Rules(), d.Lookup(), 10, 50).has_value());
}

TEST_CASE("Brackets: tokens capped under a smaller cap than maxLineBytes keep their tail unknown", "[text-brackets]")
{
    Doc d("(" + std::string(100, 'a') + ")", 50);   // tokenized under a cap of 50...
    REQUIRE(d.tokens[0].capped);
    // ...searched with no cap: the ')' at 101 sits in the tokens' scope-0 tail, so it is not taken as code.
    CHECK_FALSE(FindMatchingBracket(d.rope, 0, d.g->Rules(), d.Lookup(), 5, 0).has_value());
    CHECK_FALSE(FindMatchingBracket(d.rope, 101, d.g->Rules(), d.Lookup(), 5, 0).has_value());
    CHECK_FALSE(FindMatchingBracket(d.rope, 101, d.g->Rules(), d.Lookup(), 5, 200).has_value());
    // The same tokens searched under their own cap: the known part still matches.
    Doc k("x(1)" + std::string(100, 'a'), 50);
    REQUIRE(k.tokens[0].capped);
    CHECK(FindMatchingBracket(k.rope, k.At("("), k.g->Rules(), k.Lookup(), 5, 50) == k.At(")"));
    CHECK(FindMatchingBracket(k.rope, k.At("("), k.g->Rules(), k.Lookup(), 5, 0) == k.At(")"));
}

// ---- TE3-18 fix round 1: FindEnclosingBrackets is bounded. A depth-0 open whose forward scan fails
// marks its pair type dead, so further-out opens of that type cost nothing (was O(W^2)). The bound is
// observed through the TokenLookup call count (one call per row a scan visits): test-only, no product
// counter.

namespace
{
    struct CountingLookup
    {
        TokenLookup inner;
        std::shared_ptr<std::size_t> calls = std::make_shared<std::size_t>(0);
        TokenLookup Fn() const
        {
            return [inner = inner, calls = calls](std::uint32_t row) { ++*calls; return inner(row); };
        }
    };
}

TEST_CASE("Brackets: unmatched opens cost one failing scan per pair type, not one per nesting level", "[text-brackets]")
{
    Doc d(std::string(2000, '('));                       // one 2000-byte row of '(' and no ')'
    CountingLookup one{ d.Lookup() };
    CHECK_FALSE(FindEnclosingBrackets(d.rope, d.rope.Size(), d.g->Rules(), one.Fn(), 100, 0).has_value());
    CHECK(*one.calls <= 4u);                              // was 2001: one forward scan per '('
    CountingLookup mid{ d.Lookup() };
    CHECK_FALSE(FindEnclosingBrackets(d.rope, 1000, d.g->Rules(), mid.Fn(), 100, 0).has_value());
    CHECK(*mid.calls <= 4u);

    std::string rows;                                     // 300 rows of "(": the scans cross rows
    for (int i = 0; i < 300; ++i) rows += "(\n";
    rows += "x";
    Doc m(rows);
    CountingLookup many{ m.Lookup() };
    CHECK_FALSE(FindEnclosingBrackets(m.rope, m.rope.Size(), m.g->Rules(), many.Fn(), 0, 0).has_value());
    CHECK(*many.calls <= 2u * 301u);                      // the backward scan's rows + one forward scan (was ~45,000)

    // A dead type does not stop another type: the '{' still encloses the cursor.
    Doc mixed("{ " + std::string(500, '(') + " x }");
    const auto pair = FindEnclosingBrackets(mixed.rope, mixed.At("x"), mixed.g->Rules(), mixed.Lookup(), 100, 0);
    REQUIRE(pair.has_value());
    CHECK(pair->open == 0u);
    CHECK(pair->close == mixed.At("}"));
    // ...and a matched pair inside a run of unmatched opens of its own type is still found.
    Doc nested(std::string(50, '(') + "(x)");
    const auto inner = FindEnclosingBrackets(nested.rope, nested.At("x"), nested.g->Rules(), nested.Lookup(), 100, 0);
    REQUIRE(inner.has_value());
    CHECK(inner->open == 50u);
    CHECK(inner->close == 52u);
}

TEST_CASE("Brackets: a bracket exactly at the cap byte is unknown; a row of exactly cap bytes is not capped", "[text-brackets]")
{
    // cap 50: '(' at 0, 'a' x48, ')' at 49 (the last known byte), ')' at 50 (the first unknown byte).
    Doc d("(" + std::string(48, 'a') + "))" + std::string(60, 'a'), 50);
    REQUIRE(d.tokens[0].capped);
    CHECK(FindMatchingBracket(d.rope, 0, d.g->Rules(), d.Lookup(), 5, 50) == 49u);
    CHECK(FindMatchingBracket(d.rope, 49, d.g->Rules(), d.Lookup(), 5, 50) == 0u);
    CHECK_FALSE(FindMatchingBracket(d.rope, 50, d.g->Rules(), d.Lookup(), 5, 50).has_value());
    CHECK_FALSE(FindEnclosingBrackets(d.rope, 50, d.g->Rules(), d.Lookup(), 5, 50).has_value());   // the cursor at the cap byte

    Doc exact("(" + std::string(48, 'a') + ")", 50);   // 50 bytes: at the cap, not past it
    REQUIRE_FALSE(exact.tokens[0].capped);
    CHECK(FindMatchingBracket(exact.rope, 0, exact.g->Rules(), exact.Lookup(), 5, 50) == 49u);
    CHECK(FindMatchingBracket(exact.rope, 49, exact.g->Rules(), exact.Lookup(), 5, 50) == 0u);
    const auto pair = FindEnclosingBrackets(exact.rope, 49, exact.g->Rules(), exact.Lookup(), 5, 50);
    REQUIRE(pair.has_value());
    CHECK(*pair == BracketPair{ 0, 49 });
}

TEST_CASE("Brackets: a block comment spanning rows is skipped", "[text-brackets]")
{
    Doc d("{\n/* }\n */ }");
    const ByteOffset last = d.rope.Size() - 1;           // the final '}', after the comment closes
    CHECK(FindMatchingBracket(d.rope, 0, d.g->Rules(), d.Lookup(), 10, 0) == last);
    CHECK(FindMatchingBracket(d.rope, last, d.g->Rules(), d.Lookup(), 10, 0) == 0u);
    CHECK_FALSE(FindMatchingBracket(d.rope, d.At("}"), d.g->Rules(), d.Lookup(), 10, 0).has_value());   // the '}' in the comment
}

TEST_CASE("Brackets: depth is per pair type -- another type's close neither matches nor blocks", "[text-brackets]")
{
    // Blocky's pairs are {} and (); '}' plays the other type here.
    Doc lone("( }");
    CHECK_FALSE(FindMatchingBracket(lone.rope, 0, lone.g->Rules(), lone.Lookup(), 10, 0).has_value());
    CHECK_FALSE(FindMatchingBracket(lone.rope, 2, lone.g->Rules(), lone.Lookup(), 10, 0).has_value());
    CHECK_FALSE(FindEnclosingBrackets(lone.rope, lone.rope.Size(), lone.g->Rules(), lone.Lookup(), 10, 0).has_value());

    Doc cross("( } )");
    CHECK(FindMatchingBracket(cross.rope, 0, cross.g->Rules(), cross.Lookup(), 10, 0) == 4u);   // the '}' is ignored
    CHECK(FindMatchingBracket(cross.rope, 4, cross.g->Rules(), cross.Lookup(), 10, 0) == 0u);
    const auto pair = FindEnclosingBrackets(cross.rope, 3, cross.g->Rules(), cross.Lookup(), 10, 0);   // the cursor after '}'
    REQUIRE(pair.has_value());
    CHECK(*pair == BracketPair{ 0, 4 });
}
