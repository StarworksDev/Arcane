// Text editor TE2-17 (D-R10): editor.text.follow.maxDebounceMs registers as a
// per-machine Dev limit with its measured default and reaches Settings<>().
#include <catch2/catch_test_macros.hpp>
#include "Helpers/SettingsSweep.hpp"

#include "TextEditor/TextSettings.hpp"

#include <Arcane/Config/CVarRegistry.hpp>
#include <Arcane/Config/Settings.hpp>

#include <optional>

using namespace Arcane;

TEST_CASE("text settings (TE2-17): editor.text.follow.maxDebounceMs registers with its default", "[sweep][text-settings]")
{
    CHECK(Editor::TextFollowSettings{}.maxDebounceMs == 2000u);
    Test::RequireDefault("editor.text.follow.maxDebounceMs", CVarValue::UInt32(2000u));
    Test::SkipIfCompiledOut("editor.text.follow.maxDebounceMs");   // R3-11: Dev -- in Dist RequireDefault above proved the compile-out
    const std::optional<CVarDescInfo> info = CVarRegistry::Get().Describe("editor.text.follow.maxDebounceMs");
    REQUIRE(info.has_value());
    CHECK(info->audience == Audience::Editor);
    CHECK(info->scope == SettingScope::PreferencesMachine);
    CHECK(info->apply == ApplyMode::Live);
    CHECK(HasFlag(info->flags, CVarFlags::Dev));                // a limit
    CHECK_FALSE(info->displayName.empty());
    CHECK_FALSE(info->keywords.empty());
    CHECK_FALSE(info->help.empty());
}

TEST_CASE("text settings (TE2-17): a Code-rung maxDebounceMs reaches Settings<TextFollowSettings>()", "[sweep][text-settings]")
{
    Test::SkipIfCompiledOut("editor.text.follow.maxDebounceMs");   // R3-11: Dev, compiled out of Dist
    const Test::ScopedCodeLayer layer;
    CVarRegistry& reg = CVarRegistry::Get();
    REQUIRE(reg.Set(reg.Find("editor.text.follow.maxDebounceMs"), CVarValue::UInt32(750u), SetBy::Code) == SetResult::Applied);
    reg.PublishImmediate();
    CHECK(Settings<Editor::TextFollowSettings>().maxDebounceMs == 750u);
}
