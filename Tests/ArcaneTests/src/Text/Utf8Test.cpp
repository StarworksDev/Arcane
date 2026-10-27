// UTF-8 units (text-editor spec s3.5, s5.1): a valid scalar value, or ONE
// invalid byte. Also the first ArcaneText link proof: every out-of-line call
// below resolves into an ARC_TEXT_API export of the ArcaneText module.

#include <catch2/catch_test_macros.hpp>
#include <rapidcheck.h>
#include <rapidcheck/catch.h>

#include <Arcane/Text/Core/Utf8.hpp>

#include <algorithm>
#include <cstdint>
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

    std::string Bytes(std::initializer_list<unsigned char> bs)
    {
        std::string out;
        for (const unsigned char b : bs) out.push_back(static_cast<char>(b));
        return out;
    }
}

TEST_CASE("Utf8: DecodeAt decodes every length and rejects the Table 3-7 holes", "[text-utf8]")
{
    struct Row { std::string bytes; bool valid; std::uint32_t cp; std::uint32_t length; };
    const std::vector<Row> rows = {
        { Bytes({ 0x41 }), true, 0x41, 1 },
        { Bytes({ 0xC3, 0xA9 }), true, 0xE9, 2 },
        { Bytes({ 0xE2, 0x82, 0xAC }), true, 0x20AC, 3 },
        { Bytes({ 0xF0, 0x9F, 0x98, 0x80 }), true, 0x1F600, 4 },
        { Bytes({ 0xC0, 0xAF }), false, 0xC0, 1 },               // overlong '/'
        { Bytes({ 0xC1, 0xBF }), false, 0xC1, 1 },
        { Bytes({ 0xE0, 0x80, 0xAF }), false, 0xE0, 1 },         // overlong 3-byte
        { Bytes({ 0xED, 0xA0, 0x80 }), false, 0xED, 1 },         // surrogate D800
        { Bytes({ 0xF4, 0x90, 0x80, 0x80 }), false, 0xF4, 1 },   // above U+10FFFF
        { Bytes({ 0xF5, 0x80, 0x80, 0x80 }), false, 0xF5, 1 },
        { Bytes({ 0x80 }), false, 0x80, 1 },                     // lone continuation
        { Bytes({ 0xE2, 0x82 }), false, 0xE2, 1 },               // truncated
        { Bytes({ 0xFF }), false, 0xFF, 1 },
    };
    for (std::size_t i = 0; i < rows.size(); ++i)
    {
        INFO("row " << i);
        const Utf8::Unit u = Utf8::DecodeAt(rows[i].bytes, 0);
        CHECK(u.valid == rows[i].valid);
        CHECK(static_cast<std::uint32_t>(u.cp) == rows[i].cp);
        CHECK(static_cast<std::uint32_t>(u.length) == rows[i].length);
    }
}

TEST_CASE("Utf8: every invalid byte is its own unit", "[text-utf8]")
{
    const std::string s = "a" + Bytes({ 0xE2, 0x82 }) + "b" + Bytes({ 0xFF, 0x80 }) + S({ 0xE9 });
    CHECK(Utf8::CountUnits(s) == 7u);   // a, E2, 82, b, FF, 80, e-acute
    CHECK_FALSE(Utf8::IsValid(s));
    CHECK(Utf8::FirstInvalid(s) == 1u);
    CHECK(Utf8::IsValid(S({ U'a', 0xE9, 0x20AC, 0x1F600 })));
    CHECK(Utf8::FirstInvalid("plain") == std::string::npos);
}

TEST_CASE("Utf8: IsIncompletePrefix only accepts a prefix more bytes could complete", "[text-utf8]")
{
    CHECK(Utf8::IsIncompletePrefix(Bytes({ 0xE2 })));
    CHECK(Utf8::IsIncompletePrefix(Bytes({ 0xE2, 0x82 })));
    CHECK(Utf8::IsIncompletePrefix(Bytes({ 0xF0, 0x9F, 0x98 })));
    CHECK_FALSE(Utf8::IsIncompletePrefix(Bytes({ 0xE2, 0x41 })));
    CHECK_FALSE(Utf8::IsIncompletePrefix(Bytes({ 0xC0 })));
    CHECK_FALSE(Utf8::IsIncompletePrefix(Bytes({ 0xE0, 0x80 })));   // overlong can never complete
    CHECK_FALSE(Utf8::IsIncompletePrefix("A"));
    CHECK_FALSE(Utf8::IsIncompletePrefix(Bytes({ 0xE2, 0x82, 0xAC })));   // complete, not a prefix
}

TEST_CASE("Utf8: Append writes scalar values and WTF-8 surrogates", "[text-utf8]")
{
    CHECK(S({ 0x41 }) == "A");
    CHECK(S({ 0xE9 }) == Bytes({ 0xC3, 0xA9 }));
    CHECK(S({ 0x20AC }) == Bytes({ 0xE2, 0x82, 0xAC }));
    CHECK(S({ 0x1F600 }) == Bytes({ 0xF0, 0x9F, 0x98, 0x80 }));
    CHECK(S({ 0xD800 }) == Bytes({ 0xED, 0xA0, 0x80 }));   // FileCodec's lone-surrogate round trip
}

TEST_CASE("Utf8: PrevUnitStart walks back over exactly the forward segmentation", "[text-utf8]")
{
    rc::prop("backward boundaries == forward boundaries", [](const std::vector<unsigned char>& raw) {
        std::string s(raw.begin(), raw.end());
        std::vector<std::size_t> forward{ 0 };
        for (std::size_t i = 0; i < s.size();)
        {
            i += Utf8::DecodeAt(s, i).length;
            forward.push_back(i);
        }
        std::vector<std::size_t> backward{ s.size() };
        for (std::size_t i = s.size(); i > 0;)
        {
            i = Utf8::PrevUnitStart(s, i);
            backward.push_back(i);
        }
        std::reverse(backward.begin(), backward.end());
        RC_ASSERT(backward == forward);
    });
}
