// Text editor TE2-2: the first-visible-editor rows of editor.text.* register as
// per-machine editor preferences with their defaults; limits are Dev.
#include <catch2/catch_test_macros.hpp>
#include "Helpers/SettingsSweep.hpp"

#include "TextEditor/TextSettings.hpp"

#include <Arcane/Config/CVarRegistry.hpp>
#include <Arcane/Config/Settings.hpp>

#include <optional>
#include <string_view>

using namespace Arcane;

TEST_CASE("text settings (TE2): the rows register with their defaults", "[sweep][text-settings]")
{
    const Editor::TextSettings d{};
    CHECK(d.font == "JetBrains Mono");
    CHECK(d.fontSize == 16.0f);
    CHECK(d.lineNumbers == Editor::TextLineNumbers::Absolute);
    CHECK(d.caretBlink);
    CHECK(d.highlightCurrentLine);
    CHECK(d.openMaxMB == 512u);
    CHECK(d.recentWriteSeconds == 10u);
    CHECK_FALSE(d.ensureFinalNewline);
    CHECK_FALSE(d.trimTrailingWhitespace);
    CHECK(d.watchPollSeconds == 1.0);

    Test::RequireDefault("editor.text.font", CVarValue::String("JetBrains Mono"));
    Test::RequireDefault("editor.text.fontSize", CVarValue::Float32(16.0f));
    Test::RequireDefault("editor.text.lineNumbers", CVarValue::Enum(static_cast<std::int32_t>(Editor::TextLineNumbers::Absolute)));
    Test::RequireDefault("editor.text.caretBlink", CVarValue::Bool(true));
    Test::RequireDefault("editor.text.highlightCurrentLine", CVarValue::Bool(true));
    Test::RequireDefault("editor.text.openMaxMB", CVarValue::UInt32(512u));
    Test::RequireDefault("editor.text.recentWriteSeconds", CVarValue::UInt32(10u));
    Test::RequireDefault("editor.text.ensureFinalNewline", CVarValue::Bool(false));
    Test::RequireDefault("editor.text.trimTrailingWhitespace", CVarValue::Bool(false));
    Test::RequireDefault("editor.text.watchPollSeconds", CVarValue::Float64(1.0));
}

TEST_CASE("text settings (TE2): audience, scope, apply mode and the Dev flag on limits", "[sweep][text-settings]")
{
    CVarRegistry& reg = CVarRegistry::Get();
    for (const std::string_view n : { "editor.text.font", "editor.text.fontSize", "editor.text.lineNumbers",
                                      "editor.text.caretBlink", "editor.text.highlightCurrentLine",
                                      "editor.text.openMaxMB", "editor.text.recentWriteSeconds",
                                      "editor.text.ensureFinalNewline", "editor.text.trimTrailingWhitespace",
                                      "editor.text.watchPollSeconds" })
    {
        if (!Test::InThisBuild(n))
            continue;   // R3-11: a Dev name is compiled out of Dist (openMaxMB, recentWriteSeconds, watchPollSeconds)
        const std::optional<CVarDescInfo> info = reg.Describe(n);
        INFO("cvar " << std::string(n));
        REQUIRE(info.has_value());
        CHECK(info->audience == Audience::Editor);
        CHECK(info->scope == SettingScope::PreferencesMachine);
        CHECK(info->apply == (n == "editor.text.font" ? ApplyMode::Restart : ApplyMode::Live));
        const bool dev = n == "editor.text.openMaxMB" || n == "editor.text.recentWriteSeconds" || n == "editor.text.watchPollSeconds";
        CHECK(HasFlag(info->flags, CVarFlags::Dev) == dev);
        CHECK_FALSE(info->displayName.empty());
        CHECK_FALSE(info->keywords.empty());
        CHECK_FALSE(info->help.empty());
    }
}

TEST_CASE("text settings (TE2): a Code-rung value reaches Settings<TextSettings>()", "[sweep][text-settings]")
{
    Test::SkipIfCompiledOut("editor.text.openMaxMB");   // R3-11: Dev, compiled out of Dist
    const Test::ScopedCodeLayer layer;
    CVarRegistry& reg = CVarRegistry::Get();
    REQUIRE(reg.Set(reg.Find("editor.text.openMaxMB"), CVarValue::UInt32(64u), SetBy::Code) == SetResult::Applied);
    REQUIRE(reg.Set(reg.Find("editor.text.lineNumbers"), CVarValue::Enum(static_cast<std::int32_t>(Editor::TextLineNumbers::Hybrid)), SetBy::Code) == SetResult::Applied);
    reg.PublishImmediate();
    CHECK(Settings<Editor::TextSettings>().openMaxMB == 64u);
    CHECK(Settings<Editor::TextSettings>().lineNumbers == Editor::TextLineNumbers::Hybrid);
}
