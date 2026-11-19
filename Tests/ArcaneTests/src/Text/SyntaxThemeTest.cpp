#include <catch2/catch_test_macros.hpp>

#include "Helpers/TestEnvironment.hpp"
#include "Settings/EditorThemeSettings.hpp"
#include "Settings/SyntaxThemeSettings.hpp"
#include "Settings/ThemePresets.hpp"
#include "Settings/GraphThemeSettings.hpp"
#include "Widgets/EditorTheme.hpp"

#include <Arcane/Config/CVarRegistry.hpp>
#include <Arcane/Config/Settings.hpp>

#include <Arcane/Text/Syntax/Scope.hpp>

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

namespace
{
    std::filesystem::path PresetPath(std::string_view name) { return ThemePresetDir() / (std::string(name) + ".arctheme"); }

    const Arcane::Text::ScopeStyleRule* RuleFor(const std::vector<Arcane::Text::ScopeStyleRule>& rules, std::string_view prefix)
    {
        for (const auto& r : rules)
            if (r.prefix == prefix) return &r;
        return nullptr;
    }
}

TEST_CASE("Syntax theme: tokens resolve against the live palette; literals stay literal", "[text-theme][theme]")
{
    const auto entries = ParseSyntaxThemeJson(R"({"comment":{"color":"editor.theme.textDim","italic":true},"string":{"color":"#ce9178ff"}})");
    REQUIRE(entries.has_value());
    Theme::Palette p = Theme::kDarkPalette;
    p.textDim = ImVec4(0.0f, 1.0f, 0.0f, 1.0f);
    const auto rules = ResolveSyntaxTheme(*entries, p);
    REQUIRE(rules.size() == 2u);
    CHECK(rules[0].prefix == "comment");
    CHECK(rules[0].style.hasColor);
    CHECK(rules[0].style.italic);
    CHECK(rules[0].style.color == ImGui::ColorConvertFloat4ToU32(p.textDim));
    CHECK(rules[1].style.color == IM_COL32(0xce, 0x91, 0x78, 0xff));
}

TEST_CASE("Syntax theme: the built-in default uses palette tokens only and covers the v1 scopes", "[text-theme][theme]")
{
    for (const SyntaxThemeEntry& e : BuiltInSyntaxTheme())
    {
        INFO(e.prefix);
        CHECK_FALSE(e.token.empty());
    }
    const auto rules = ActiveSyntaxRules("", Theme::kDarkPalette);
    for (const char* prefix : { "comment", "string", "constant.numeric", "keyword", "entity.name", "markup.heading",
                                "markup.log.level.warning", "markup.log.level.error", "markup.log.message.warning",
                                "markup.log.message.error", "invalid" })
    {
        INFO(prefix);
        CHECK(RuleFor(rules, prefix) != nullptr);
    }
    CHECK(RuleFor(rules, "markup.log.level.warning")->style.color == ImGui::ColorConvertFloat4ToU32(Theme::kDarkPalette.warning));
    CHECK(RuleFor(rules, "markup.log.level.error")->style.color == ImGui::ColorConvertFloat4ToU32(Theme::kDarkPalette.error));
    // An unreadable setting falls back to the built-in rules instead of colouring nothing.
    const auto fallback = ActiveSyntaxRules("{not json", Theme::kDarkPalette);
    REQUIRE(fallback.size() == rules.size());
    REQUIRE_FALSE(fallback.empty());
    CHECK(fallback[0].prefix == rules[0].prefix);
    CHECK(fallback[0].style.color == rules[0].style.color);
}

TEST_CASE("Syntax theme: a hand-built entry with a bad token resolves to the text colour", "[text-theme][theme]")
{
    Theme::Palette p = Theme::kDarkPalette;
    p.text = ImVec4(0.1f, 0.2f, 0.3f, 1.0f);
    std::vector<SyntaxThemeEntry> entries(3);
    entries[0].prefix = "short";
    entries[0].token = "editor";                       // shorter than the "editor.theme." prefix
    entries[1].prefix = "unprefixed";
    entries[1].token = "textDim";                      // a real field, but no prefix
    entries[2].prefix = "unknown";
    entries[2].token = "editor.theme.noSuchField";     // prefixed, names no palette field
    const auto rules = ResolveSyntaxTheme(entries, p);
    REQUIRE(rules.size() == 3u);
    const ImU32 text = ImGui::ColorConvertFloat4ToU32(p.text);
    for (const auto& r : rules)
    {
        INFO(r.prefix);
        CHECK(r.style.color == text);
    }
}

TEST_CASE("Syntax theme: Dark and Light ship syntax blocks; High Contrast uses the built-in default", "[text-theme][theme]")
{
    const auto dark = ReadThemeFile(PresetPath("Dark"));
    const auto light = ReadThemeFile(PresetPath("Light"));
    const auto hc = ReadThemeFile(PresetPath("HighContrast"));
    REQUIRE(dark.has_value());
    REQUIRE(light.has_value());
    REQUIRE(hc.has_value());
    REQUIRE(dark->syntaxJson.has_value());
    REQUIRE(light->syntaxJson.has_value());
    CHECK_FALSE(hc->syntaxJson.has_value());
    const auto darkRules = ActiveSyntaxRules(*dark->syntaxJson, Theme::kDarkPalette);
    REQUIRE(RuleFor(darkRules, "string") != nullptr);
    CHECK(RuleFor(darkRules, "string")->style.color == IM_COL32(0xce, 0x91, 0x78, 0xff));
    CHECK(RuleFor(darkRules, "markup.log.level.warning")->style.color == ImGui::ColorConvertFloat4ToU32(Theme::kDarkPalette.warning));
    const auto lightRules = ActiveSyntaxRules(*light->syntaxJson, Theme::kDarkPalette);
    REQUIRE(RuleFor(lightRules, "string") != nullptr);
    CHECK(RuleFor(lightRules, "string")->style.color == IM_COL32(0xa3, 0x15, 0x15, 0xff));

    // High Contrast has no block: the built-in rules resolve against ITS palette.
    const Theme::Palette hcPalette = ToPalette(ApplyThemeFileTo(*hc, EditorThemeSettings{}));
    const auto hcRules = ActiveSyntaxRules("", hcPalette);
    REQUIRE(RuleFor(hcRules, "markup.log.level.warning") != nullptr);
    REQUIRE(RuleFor(hcRules, "markup.log.level.error") != nullptr);
    CHECK(RuleFor(hcRules, "markup.log.level.warning")->style.color == ImGui::ColorConvertFloat4ToU32(hcPalette.warning));
    CHECK(RuleFor(hcRules, "markup.log.level.error")->style.color == ImGui::ColorConvertFloat4ToU32(hcPalette.error));
}
