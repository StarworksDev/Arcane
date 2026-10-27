// Grapheme clusters (text-editor spec s5.1): the UAX #29 subset, invalid bytes
// as their own clusters (s3.5), and the rope-level walk across leaf seams.

#include <catch2/catch_test_macros.hpp>
#include <rapidcheck.h>
#include <rapidcheck/catch.h>

#include <Arcane/Text/Core/Graphemes.hpp>
#include <Arcane/Text/Core/Utf8.hpp>

#include <algorithm>
#include <initializer_list>
#include <string>
#include <vector>

using namespace Arcane::Text;

namespace
{
    std::string S(std::initializer_list<char32_t> cps)
    {
        std::string out;
        for (const char32_t cp : cps) Utf8::Append(out, cp);
        return out;
    }

    std::vector<std::size_t> Forward(std::string_view s)
    {
        std::vector<std::size_t> b{ 0 };
        for (std::size_t i = 0; i < s.size();)
        {
            i = NextGraphemeBoundary(s, i);
            b.push_back(i);
        }
        return b;
    }

    std::vector<std::size_t> Backward(std::string_view s)
    {
        std::vector<std::size_t> b{ s.size() };
        for (std::size_t i = s.size(); i > 0;)
        {
            i = PrevGraphemeBoundary(s, i);
            b.push_back(i);
        }
        std::reverse(b.begin(), b.end());
        return b;
    }
}

TEST_CASE("Graphemes: the range tables are sorted and disjoint", "[text-grapheme]")
{
    for (const GraphemeClass c : { GraphemeClass::Control, GraphemeClass::Extend, GraphemeClass::SpacingMark,
                                   GraphemeClass::ExtendedPictographic })
    {
        const std::span<const CodePointRange> t = Detail::GraphemeTable(c);
        REQUIRE_FALSE(t.empty());
        for (std::size_t i = 0; i < t.size(); ++i)
        {
            INFO("range " << i);
            CHECK(t[i].lo <= t[i].hi);
            if (i > 0) CHECK(t[i - 1].hi < t[i].lo);
        }
    }
}

TEST_CASE("Graphemes: UAX #29 subset boundaries, forward and backward", "[text-grapheme]")
{
    struct Row { const char* name; std::string text; std::vector<std::size_t> bounds; };
    const std::vector<Row> rows = {
        { "ascii", "abc", { 0, 1, 2, 3 } },
        { "combining acute joins its base", S({ U'e', 0x301, U'x' }), { 0, 3, 4 } },
        { "CR LF is one cluster", "\r\n", { 0, 2 } },
        { "LF CR is two", "\n\r", { 0, 1, 2 } },
        { "tab is a control", "a\t", { 0, 1, 2 } },
        { "emoji with a skin-tone modifier", S({ 0x1F44D, 0x1F3FD }), { 0, 8 } },
        { "family ZWJ sequence", S({ 0x1F468, 0x200D, 0x1F469, 0x200D, 0x1F467 }), { 0, 18 } },
        { "two flags", S({ 0x1F1E9, 0x1F1EA, 0x1F1EB, 0x1F1F7 }), { 0, 8, 16 } },
        { "an odd regional indicator stands alone", S({ 0x1F1E9, 0x1F1EA, 0x1F1EB }), { 0, 8, 12 } },
        { "an invalid byte stands alone", "a" + std::string(1, static_cast<char>(0xFF)) + S({ 0x301 }), { 0, 1, 2, 4 } },
        { "a truncated sequence is two invalid bytes", std::string("\xE2\x82", 2), { 0, 1, 2 } },
        { "devanagari spacing mark", S({ 0x915, 0x93F }), { 0, 6 } },
        { "heart with variation selector 16", S({ 0x2764, 0xFE0F }), { 0, 6 } },
        { "ZWJ after a letter does not join the next letter", S({ U'a', 0x200D, U'b' }), { 0, 4, 5 } },
        { "a lone ZWJ", S({ 0x200D }), { 0, 3 } },
    };
    for (const Row& r : rows)
    {
        INFO(r.name);
        CHECK(Forward(r.text) == r.bounds);
        CHECK(Backward(r.text) == r.bounds);
    }
    CHECK(CountGraphemes(S({ 0x1F468, 0x200D, 0x1F469 })) == 1u);
    CHECK(ClassifyGrapheme(0x200D) == GraphemeClass::ZWJ);
    CHECK(ClassifyGrapheme(0x1F1E6) == GraphemeClass::RegionalIndicator);
    CHECK(ClassifyGrapheme(U'a') == GraphemeClass::Other);
}

TEST_CASE("Graphemes: rope-level boundaries match the string walk across leaf seams", "[text-grapheme]")
{
    rc::prop("rope walk == string walk", [] {
        static const std::vector<std::string> pieces = {
            "a", " ", "\n", S({ U'e', 0x301 }), S({ 0x1F468, 0x200D, 0x1F469 }), S({ 0x1F1E9, 0x1F1EA }),
            S({ 0x1F1EB }), std::string(1, static_cast<char>(0xFF)), S({ 0x2764, 0xFE0F }), S({ 0x915, 0x93F }),
            S({ 0x301 }), S({ 0x200D }),
            // Clusters longer than the 64-byte scan window, so the window end
            // cuts one of their 2- or 4-byte code points (finding 1.1).
            [] { std::string s = "a"; for (int i = 0; i < 40; ++i) Utf8::Append(s, 0x301); return s; }(),
            [] { std::string s; for (int i = 0; i < 12; ++i) { Utf8::Append(s, 0x1F468); Utf8::Append(s, 0x200D); } Utf8::Append(s, 0x1F469); return s; }(),
        };
        std::string text;
        const auto n = *rc::gen::inRange<std::size_t>(0, 60);
        for (std::size_t i = 0; i < n; ++i) text += pieces[*rc::gen::inRange<std::size_t>(0, pieces.size())];
        const Rope rope = Rope::FromUtf8(text, 8);
        const std::vector<std::size_t> expected = Forward(text);
        std::vector<std::size_t> walk{ 0 };
        for (ByteOffset at = 0; at < rope.Size();)
        {
            at = NextGraphemeBoundary(rope, at);
            walk.push_back(static_cast<std::size_t>(at));
        }
        RC_ASSERT(walk == expected);
        std::vector<std::size_t> back{ static_cast<std::size_t>(rope.Size()) };
        for (ByteOffset at = rope.Size(); at > 0;)
        {
            at = PrevGraphemeBoundary(rope, at);
            back.push_back(static_cast<std::size_t>(at));
        }
        std::reverse(back.begin(), back.end());
        RC_ASSERT(back == expected);
    });
}

TEST_CASE("Graphemes: a cluster longer than the scan window is still found whole", "[text-grapheme]")
{
    std::string text = "a";
    for (int i = 0; i < 300; ++i) Utf8::Append(text, 0x301);
    text += "b";   // 1 + 600 + 1 bytes
    const Rope rope = Rope::FromUtf8(text, 16);
    CHECK(NextGraphemeBoundary(rope, 0) == 601u);   // the 64-byte window ends inside the 32nd U+0301
    CHECK(PrevGraphemeBoundary(rope, 601) == 0u);
    CHECK(PrevGraphemeBoundary(rope, 602) == 601u);

    // A ZWJ emoji chain whose 10th emoji is cut by the window end (byte 63 is
    // its F0 lead): 9 x (4 + 3) = 63, then 0x1F468 again.
    std::string chain;
    for (int i = 0; i < 12; ++i) { Utf8::Append(chain, 0x1F468); Utf8::Append(chain, 0x200D); }
    Utf8::Append(chain, 0x1F469);   // 12 x 7 + 4 = 88 bytes, one cluster
    const Rope emoji = Rope::FromUtf8(chain + "z", 16);
    CHECK(NextGraphemeBoundary(emoji, 0) == 88u);
    CHECK(PrevGraphemeBoundary(emoji, 88) == 0u);

    // A genuinely invalid byte at a window end is still a boundary: "a" plus
    // 31 x U+0301 fills bytes 0..62, byte 63 is a lone E2. The first window
    // ends right after E2 (an incomplete prefix, so undetermined); the doubled
    // window sees E2 followed by 'q' and stops at 63.
    std::string bad = "a";
    for (int i = 0; i < 31; ++i) Utf8::Append(bad, 0x301);
    bad += std::string("\xE2", 1) + "q" + std::string(100, 'x');
    const Rope invalid = Rope::FromUtf8(bad, 16);
    CHECK(NextGraphemeBoundary(invalid, 0) == 63u);
    CHECK(NextGraphemeBoundary(invalid, 63) == 64u);
}
