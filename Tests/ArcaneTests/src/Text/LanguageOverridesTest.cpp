#include <catch2/catch_test_macros.hpp>

#include <Arcane/Text/Syntax/LanguageOverrides.hpp>

using namespace Arcane::Text;

TEST_CASE("LanguageOverrides: parse, normalise, skip malformed entries", "[text-registry]")
{
    const auto v = ParseLanguageOverrides(" .CFG = INI ; txt=Markdown;;=Lua;.x=; .log = Arcane Log ");
    REQUIRE(v.size() == 3u);
    CHECK(v[0].extension == ".cfg");   CHECK(v[0].grammar == "INI");
    CHECK(v[1].extension == ".txt");   CHECK(v[1].grammar == "Markdown");   // a missing dot is added
    CHECK(v[2].extension == ".log");   CHECK(v[2].grammar == "Arcane Log"); // inner spaces of a name survive
    CHECK(ParseLanguageOverrides("").empty());
}

TEST_CASE("LanguageOverrides: format round-trips and Set replaces or appends one extension", "[text-registry]")
{
    const std::string text = ".cfg=INI;.txt=Markdown";
    CHECK(FormatLanguageOverrides(ParseLanguageOverrides(text)) == text);
    CHECK(SetLanguageOverride(text, ".TXT", "YAML") == ".cfg=INI;.txt=YAML");
    CHECK(SetLanguageOverride(text, "ini", "TOML") == ".cfg=INI;.txt=Markdown;.ini=TOML");
    CHECK(SetLanguageOverride(text, ".cfg", "") == ".txt=Markdown");   // empty grammar removes the entry
}

TEST_CASE("LanguageOverrides: Set with no extension leaves the text unchanged", "[text-registry]")
{
    // An extension Parse would drop (empty after trimming, or a bare dot) must
    // not be stored as a dead "=X" segment.
    const std::string text = ".cfg=INI;.txt=Markdown";
    CHECK(SetLanguageOverride(text, "", "YAML") == text);
    CHECK(SetLanguageOverride(text, "   ", "YAML") == text);
    CHECK(SetLanguageOverride(text, ".", "YAML") == text);
    CHECK(SetLanguageOverride(text, ".", "") == text);
}
