#include <catch2/catch_test_macros.hpp>

#include "Helpers/TestEnvironment.hpp"
#include "Settings/SyntaxThemeSettings.hpp"
#include "Settings/ThemePresets.hpp"
#include "Settings/GraphThemeSettings.hpp"
#include "Widgets/EditorTheme.hpp"

#include <Arcane/Config/CVarRegistry.hpp>
#include <Arcane/Config/Settings.hpp>

#include <fstream>

using namespace Arcane::Editor;

TEST_CASE("Syntax theme: a block parses into entries and back to canonical JSON", "[text-theme][theme]")
{
    const auto entries = ParseSyntaxThemeJson(R"({"comment":{"color":"editor.theme.textDim","italic":true},)"
                                              R"("string.quoted":{"color":"#ce9178ff"},"keyword":{"color":"#c586c0","bold":true}})");
    REQUIRE(entries.has_value());
    REQUIRE(entries->size() == 3u);
    CHECK((*entries)[0].prefix == "comment");
    CHECK((*entries)[0].token == "editor.theme.textDim");
    CHECK((*entries)[0].italic);
    CHECK((*entries)[1].prefix == "string.quoted");
    CHECK((*entries)[1].token.empty());
    CHECK(FormatHexColor((*entries)[1].color) == "#ce9178ff");
    CHECK((*entries)[2].bold);
    const std::string json = SyntaxThemeJson(*entries);
    CHECK(json == R"({"comment":{"color":"editor.theme.textDim","italic":true},"string.quoted":{"color":"#ce9178ff"},)"
                  R"("keyword":{"color":"#c586c0ff","bold":true}})");
    const auto again = ParseSyntaxThemeJson(json);
    REQUIRE(again.has_value());
    CHECK(SyntaxThemeJson(*again) == json);
    CHECK(ParseSyntaxThemeJson("")->empty());
}

TEST_CASE("Syntax theme: a bad entry is refused naming its key", "[text-theme][theme]")
{
    auto e = ParseSyntaxThemeJson(R"({"string":{"color":"#zzzzzz"}})");
    REQUIRE_FALSE(e.has_value());
    CHECK(e.error().find("string") != std::string::npos);
    e = ParseSyntaxThemeJson(R"({"string":{"color":"editor.theme.noSuchToken"}})");
    REQUIRE_FALSE(e.has_value());
    CHECK(e.error().find("noSuchToken") != std::string::npos);
    e = ParseSyntaxThemeJson(R"({"string":{"color":"#ffffff","underline":true}})");
    REQUIRE_FALSE(e.has_value());
    CHECK(e.error().find("underline") != std::string::npos);
    e = ParseSyntaxThemeJson(R"({"string..x":{"color":"#ffffff"}})");
    REQUIRE_FALSE(e.has_value());
    e = ParseSyntaxThemeJson(R"({"string":{"italic":true}})");
    REQUIRE_FALSE(e.has_value());   // "color" is required
    e = ParseSyntaxThemeJson(R"(["string"])");
    REQUIRE_FALSE(e.has_value());
}

TEST_CASE("Syntax theme: a theme file's syntax block is read, written and applied", "[text-theme][theme]")
{
    Arcane::Test::TempDir dir("syntax_theme");
    const auto path = dir.path / "Mine.arctheme";
    {
        std::ofstream out(path, std::ios::binary);
        out << R"({"format":"arctheme","version":1,"name":"Mine","colors":{"editor.theme.panel":"#101010ff"},)"
               R"("syntax":{"string":{"color":"#ff0000ff"}}})";
    }
    const auto file = ReadThemeFile(path);
    REQUIRE(file.has_value());
    REQUIRE(file->syntaxJson.has_value());
    CHECK(*file->syntaxJson == R"({"string":{"color":"#ff0000ff"}})");

    Arcane::CVarRegistry& reg = Arcane::CVarRegistry::Get();
    CHECK(ApplySyntaxThemeToRegistry(*file, reg));
    reg.PublishImmediate();
    CHECK(Arcane::Settings<EditorSyntaxThemeSettings>().rules == *file->syntaxJson);

    // A theme without a block resets to the built-in default (spec s4.5).
    ThemeFile plain = *file;
    plain.syntaxJson.reset();
    CHECK(ApplySyntaxThemeToRegistry(plain, reg));
    reg.PublishImmediate();
    CHECK(Arcane::Settings<EditorSyntaxThemeSettings>().rules.empty());
    reg.RevertLayer(Arcane::SetBy::EditorUser);
    reg.PublishImmediate();

    // Export carries the block.
    const auto out = dir.path / "Exported.arctheme";
    std::string error;
    REQUIRE(WriteThemeFile(out, "Exported", Theme::kDarkPalette, CurrentGraphThemeColors(), *file->syntaxJson, &error));
    const auto back = ReadThemeFile(out);
    REQUIRE(back.has_value());
    CHECK(back->syntaxJson == file->syntaxJson);
}

TEST_CASE("Syntax theme: a malformed syntax block refuses the whole theme file", "[text-theme][theme]")
{
    Arcane::Test::TempDir dir("syntax_theme_bad");
    const auto path = dir.path / "Bad.arctheme";
    {
        std::ofstream out(path, std::ios::binary);
        out << R"({"format":"arctheme","version":1,"name":"Bad","colors":{},"syntax":{"string":{"color":"red"}}})";
    }
    const auto file = ReadThemeFile(path);
    REQUIRE_FALSE(file.has_value());
    CHECK(file.error().find("syntax") != std::string::npos);
}

TEST_CASE("sweep: editor.theme.syntax.rules defaults to empty (the built-in colours) and is Hidden", "[sweep][text]")
{
    CHECK(EditorSyntaxThemeSettings{}.rules.empty());
    const auto e = Arcane::CVarRegistry::Get().Explain("editor.theme.syntax.rules");
    REQUIRE(e.has_value());
    CHECK(e->type == Arcane::CVarType::String);
    CHECK(Arcane::HasFlag(e->flags, Arcane::CVarFlags::Hidden));
}
