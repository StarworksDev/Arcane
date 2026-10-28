// editor.text.* (text-editor spec s8): the defaults are the spec's, the
// metadata is what the inventory declares, and each published value reaches
// the core through its mapper. Later TE tasks add their rows here.

#include <catch2/catch_test_macros.hpp>
#include "Helpers/SettingsSweep.hpp"

#include "TextEditor/TextSettings.hpp"

#include <Arcane/Config/CVarRegistry.hpp>
#include <Arcane/Config/Settings.hpp>

#include <optional>
#include <string>
#include <string_view>

using namespace Arcane;

namespace
{
    // Dist-safe (CI runs Dist): a Dev name proves its compile-out and is skipped.
    void RequireMeta(std::string_view name, SettingScope scope, bool dev)
    {
        if (!Test::InThisBuild(name)) return;
        const std::optional<CVarDescInfo> d = CVarRegistry::Get().Describe(name);
        INFO("cvar " << std::string(name));
        REQUIRE(d.has_value());
        CHECK(d->audience == Audience::Editor);
        CHECK(d->scope == scope);
        CHECK(d->apply == ApplyMode::Live);
        CHECK(HasFlag(d->flags, CVarFlags::Dev) == dev);
        CHECK_FALSE(d->help.empty());
        CHECK_FALSE(d->displayName.empty());
    }
}

TEST_CASE("text settings: undo defaults are the spec's and the core's fallback", "[sweep][text-settings]")
{
    const Editor::TextSettings s{};
    CHECK(s.undoGroupMs == 300u);
    CHECK(s.undoMemoryMB == 64u);
    Test::RequireDefault("editor.text.undoGroupMs", CVarValue::UInt32(300u));
    Test::RequireDefault("editor.text.undoMemoryMB", CVarValue::UInt32(64u));
    const Text::UndoPolicy mapped = Editor::ToUndoPolicy(s);
    const Text::UndoPolicy core{};
    CHECK(mapped.groupMs == core.groupMs);
    CHECK(mapped.memoryBytes == core.memoryBytes);
    RequireMeta("editor.text.undoGroupMs", SettingScope::PreferencesMachine, false);
    RequireMeta("editor.text.undoMemoryMB", SettingScope::PreferencesMachine, true);
}

TEST_CASE("text settings: the published undo values reach the buffer's policy", "[sweep][text-settings]")
{
    Test::SkipIfCompiledOut("editor.text.undoMemoryMB");   // Dev: compiled out of Dist
    Test::ScopedCodeLayer layer;
    CVarRegistry& reg = CVarRegistry::Get();
    REQUIRE(reg.Set(reg.Find("editor.text.undoGroupMs"), CVarValue::UInt32(50u), SetBy::Code) == SetResult::Applied);
    REQUIRE(reg.Set(reg.Find("editor.text.undoMemoryMB"), CVarValue::UInt32(2u), SetBy::Code) == SetResult::Applied);
    reg.PublishImmediate();
    const Text::UndoPolicy p = Editor::ToUndoPolicy(Settings<Editor::TextSettings>());
    CHECK(p.groupMs == 50u);
    CHECK(p.memoryBytes == std::uint64_t(2) * 1024 * 1024);
}

TEST_CASE("text settings: defaultLineEnding is LF, per project, and reaches DecodeOptions", "[sweep][text-settings]")
{
    CHECK(Editor::TextSettings{}.defaultLineEnding == Editor::TextLineEnding::LF);
    Test::RequireDefault("editor.text.defaultLineEnding", CVarValue::Enum(0));
    RequireMeta("editor.text.defaultLineEnding", SettingScope::PreferencesProject, false);
    CHECK(Editor::ToDecodeOptions(Editor::TextSettings{}).defaultEol == Text::Eol::LF);
    Test::ScopedCodeLayer layer;
    CVarRegistry& reg = CVarRegistry::Get();
    REQUIRE(reg.Set(reg.Find("editor.text.defaultLineEnding"), CVarValue::Enum(1), SetBy::Code) == SetResult::Applied);
    reg.PublishImmediate();
    CHECK(Editor::ToDecodeOptions(Settings<Editor::TextSettings>()).defaultEol == Text::Eol::CRLF);
}

TEST_CASE("text settings: indentation defaults, scopes, and ApplyEditSettings", "[sweep][text-settings]")
{
    const Editor::TextSettings s{};
    CHECK(s.tabSize == 4u);
    CHECK(s.insertSpaces);
    CHECK(s.autoIndent);
    Test::RequireDefault("editor.text.tabSize", CVarValue::UInt32(4u));
    Test::RequireDefault("editor.text.insertSpaces", CVarValue::Bool(true));
    Test::RequireDefault("editor.text.autoIndent", CVarValue::Bool(true));
    RequireMeta("editor.text.tabSize", SettingScope::PreferencesProject, false);
    RequireMeta("editor.text.insertSpaces", SettingScope::PreferencesProject, false);
    RequireMeta("editor.text.autoIndent", SettingScope::PreferencesMachine, false);
    const Text::EditContext core{};
    Text::EditContext mapped;
    Editor::ApplyEditSettings(s, mapped);
    CHECK(mapped.tabSize == core.tabSize);
    CHECK(mapped.insertSpaces == core.insertSpaces);
    CHECK(mapped.autoIndent == core.autoIndent);

    Test::ScopedCodeLayer layer;
    CVarRegistry& reg = CVarRegistry::Get();
    REQUIRE(reg.Set(reg.Find("editor.text.tabSize"), CVarValue::UInt32(2u), SetBy::Code) == SetResult::Applied);
    REQUIRE(reg.Set(reg.Find("editor.text.insertSpaces"), CVarValue::Bool(false), SetBy::Code) == SetResult::Applied);
    REQUIRE(reg.Set(reg.Find("editor.text.autoIndent"), CVarValue::Bool(false), SetBy::Code) == SetResult::Applied);
    reg.PublishImmediate();
    Editor::ApplyEditSettings(Settings<Editor::TextSettings>(), mapped);
    CHECK(mapped.tabSize == 2u);
    CHECK_FALSE(mapped.insertSpaces);
    CHECK_FALSE(mapped.autoIndent);
}

TEST_CASE("text settings: maxCursors is 10000, Dev, and reaches the edit context", "[sweep][text-settings]")
{
    CHECK(Editor::TextSettings{}.maxCursors == 10000u);
    CHECK(Text::EditContext{}.maxCursors == Editor::TextSettings{}.maxCursors);
    Test::SkipIfCompiledOut("editor.text.maxCursors");   // Dev: compiled out of Dist
    Test::RequireDefault("editor.text.maxCursors", CVarValue::UInt32(10000u));
    RequireMeta("editor.text.maxCursors", SettingScope::PreferencesMachine, true);
    Test::ScopedCodeLayer layer;
    CVarRegistry& reg = CVarRegistry::Get();
    REQUIRE(reg.Set(reg.Find("editor.text.maxCursors"), CVarValue::UInt32(50u), SetBy::Code) == SetResult::Applied);
    reg.PublishImmediate();
    Text::EditContext ctx;
    Editor::ApplyEditSettings(Settings<Editor::TextSettings>(), ctx);
    CHECK(ctx.maxCursors == 50u);
}
