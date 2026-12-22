// TE4-3 (spec s8): the s8 list is the contract -- every editor.text.* name it
// lists is a registered Editor preference; the budgets and limits are Dev rows;
// the spec-fixed defaults hold; TE4's own six rows have their defaults.
#include <catch2/catch_test_macros.hpp>
#include "Helpers/SettingsSweep.hpp"
#include "TextEditor/TextSettings.hpp"
#include <Arcane/Config/CVarRegistry.hpp>
#include <Arcane/Config/Settings.hpp>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <vector>

using namespace Arcane;

namespace
{
    std::int64_t AsInteger(const CVarValue& v)
    {
        switch (v.type)
        {
        case CVarType::Int32:  return v.AsInt32();
        case CVarType::UInt32: return static_cast<std::int64_t>(v.AsUInt32());
        case CVarType::Int64:  return v.AsInt64();
        case CVarType::UInt64: return static_cast<std::int64_t>(v.AsUInt64());
        default: FAIL("not an integer cvar"); return 0;
        }
    }

    std::string MissingOf(std::span<const std::string_view> fields, std::string_view prefix)
    {
        std::string missing;
        for (std::string_view field : fields)
        {
            const std::string name = std::string(prefix) + std::string(field);
            // R3-11: a Dev cvar is compiled out of Dist (CI runs ArcaneTests there too); only that absence is allowed.
            if (!CVarRegistry::Get().Describe(name) && !Test::CompiledOutOfThisBuild(name)) missing += "  " + name + "\n";
        }
        return missing;
    }
}

TEST_CASE("text settings contract: every editor.text.* name spec s8 lists (TE1-TE4 owners) is a registered Editor preference", "[text-settings][sweep]")
{
    constexpr std::string_view kS8[] = {
        "font", "fontSize", "tabSize", "insertSpaces", "detectIndentation", "lineNumbers", "rulers", "renderWhitespace",
        "indentGuides", "caretBlink", "highlightCurrentLine", "undoGroupMs", "undoMemoryMB", "syntaxMaxMB", "openMaxMB",
        "longLineMaxBytes", "multilineSearchMaxMB", "maxCursors", "tokenizeLineBudgetUs", "highlightFrameBudgetMs",
        "syncCatchUpLines", "syncCatchUpBudgetUs", "regexMatchLimit", "regexDepthLimit", "ensureFinalNewline",
        "trimTrailingWhitespace", "languageByExtension", "autoClosePairs", "autoIndent",
    };
    const std::string missing = MissingOf(kS8, "editor.text.");
    INFO("spec s8 names not registered:\n" << missing);
    CHECK(missing.empty());
    for (std::string_view field : kS8)
    {
        const std::string name = "editor.text." + std::string(field);
        const std::optional<CVarDescInfo> d = CVarRegistry::Get().Describe(name);
        if (!d) continue;
        INFO(name);
        CHECK(d->audience == Audience::Editor);
        CHECK(d->scope != SettingScope::Project);   // Preferences: Machine, or Project for the indentation overrides
        CHECK_FALSE(d->help.empty());
    }
}

// The s8 amendment (CANON D29) adds these names to the contract. Only the ones
// registered by the end of TE4 are listed: TE1-11 defaultLineEnding, TE2-2
// recentWriteSeconds / watchPollSeconds, TE3-3 bracketScanMaxLines, and TE4-18
// appends detectIndentationRows. TE6's extras live in the hidden TE6 cases below.
TEST_CASE("text settings contract: the s8 amendment's extras registered by TE1-TE4 are Editor preferences", "[text-settings][sweep]")
{
    constexpr std::string_view kS8Amended[] = {
        "defaultLineEnding", "recentWriteSeconds", "watchPollSeconds", "bracketScanMaxLines",
    };
    const std::string missing = MissingOf(kS8Amended, "editor.text.");
    INFO("s8 amendment names not registered:\n" << missing);
    CHECK(missing.empty());
    for (std::string_view field : kS8Amended)
    {
        const std::string name = "editor.text." + std::string(field);
        const std::optional<CVarDescInfo> d = CVarRegistry::Get().Describe(name);
        if (!d) continue;
        INFO(name);
        CHECK(d->audience == Audience::Editor);
        CHECK(d->scope != SettingScope::Project);
        CHECK_FALSE(d->help.empty());
    }
    const std::optional<CVarDescInfo> eol = CVarRegistry::Get().Describe("editor.text.defaultLineEnding");
    REQUIRE(eol.has_value());
    CHECK(eol->scope == SettingScope::PreferencesProject);   // CANON A12: a project may pin its line ending
}

TEST_CASE("text settings contract: budgets and limits are Dev rows; the spec-fixed defaults hold", "[text-settings][sweep]")
{
    constexpr std::string_view kDev[] = {
        "undoMemoryMB", "syntaxMaxMB", "openMaxMB", "longLineMaxBytes", "multilineSearchMaxMB", "maxCursors",
        "tokenizeLineBudgetUs", "highlightFrameBudgetMs", "syncCatchUpLines", "syncCatchUpBudgetUs",
        "regexMatchLimit", "regexDepthLimit", "bracketScanMaxLines", "recentWriteSeconds", "watchPollSeconds",
    };
    for (std::string_view field : kDev)
    {
        const std::string name = "editor.text." + std::string(field);
        INFO(name);
        if (!Test::InThisBuild(name)) continue;   // R3-11: Dist compiles the Dev rows out (and this proves it)
        const std::optional<CVarDescInfo> d = CVarRegistry::Get().Describe(name);
        REQUIRE(d.has_value());
        CHECK(HasFlag(d->flags, CVarFlags::Dev));
    }
    const std::pair<std::string_view, std::int64_t> kFixed[] = {   // the numbers spec s3 / s4 state
        { "undoGroupMs", 300 }, { "undoMemoryMB", 64 }, { "syntaxMaxMB", 32 }, { "openMaxMB", 512 },
        { "longLineMaxBytes", 65536 }, { "multilineSearchMaxMB", 64 }, { "maxCursors", 10000 }, { "syncCatchUpLines", 200 },
    };
    for (const auto& [field, value] : kFixed)
    {
        const std::string name = "editor.text." + std::string(field);
        INFO(name);
        if (!Test::InThisBuild(name)) continue;   // R3-11: all but undoGroupMs are Dev rows
        CHECK(AsInteger(Test::RegisteredDefault(name)) == value);
    }
}

TEST_CASE("text settings: TE4's rows -- rulers, whitespace, indent guides, multi-line search limit, indentation detection, auto-close", "[text-settings][sweep]")
{
    Test::RequireDefault("editor.text.rulers", CVarValue::String(""));
    Test::RequireDefault("editor.text.renderWhitespace", CVarValue::Enum(2));   // Selection
    Test::RequireDefault("editor.text.indentGuides", CVarValue::Bool(true));
    Test::RequireDefault("editor.text.detectIndentation", CVarValue::Bool(true));
    Test::RequireDefault("editor.text.autoClosePairs", CVarValue::Bool(true));
    const std::optional<CVarDescInfo> ws = CVarRegistry::Get().Describe("editor.text.renderWhitespace");
    REQUIRE(ws.has_value());
    CHECK(ws->enumNames == std::vector<std::string>{ "None", "Boundary", "Selection", "All" });
    const std::optional<CVarDescInfo> detect = CVarRegistry::Get().Describe("editor.text.detectIndentation");
    REQUIRE(detect.has_value());
    CHECK(detect->scope == SettingScope::PreferencesProject);       // spec s8: a project may override indentation
    static_assert(std::is_same_v<decltype(Editor::TextSettings{}.multilineSearchMaxMB), std::uint32_t>);   // CANON A12
    CHECK(Editor::TextSettings{}.multilineSearchMaxMB == 64u);
}

TEST_CASE("text settings: editor.text.multilineSearchMaxMB -- its default, and the published block follows the cvar", "[text-settings][sweep]")
{
    Test::SkipIfCompiledOut("editor.text.multilineSearchMaxMB");   // R3-11: a Dev limit, compiled out of Dist
    Test::RequireDefault("editor.text.multilineSearchMaxMB", CVarValue::UInt32(64));
    const Test::ScopedCodeLayer layer;
    CVarRegistry& reg = CVarRegistry::Get();
    REQUIRE(reg.Set(reg.Find("editor.text.multilineSearchMaxMB"), CVarValue::UInt32(3), SetBy::Code) == SetResult::Applied);
    reg.PublishImmediate();
    CHECK(Arcane::Settings<Editor::TextSettings>().multilineSearchMaxMB == 3u);   // the published block follows the cvar
}

// Follow + recovery rows (CANON A12): TE6-3 registers followPollSeconds and
// followChunkKB; TE6-13 registers recoveryMaxMB and recoveryIntervalSeconds and
// removes the "." from this tag (TE6-3 runs first in the execution order).
TEST_CASE("text settings contract: the Follow and recovery names TE6 registers", "[text-settings][.te6-recovery-contract]")
{
    constexpr std::string_view kTe6Recovery[] = { "recoveryMaxMB", "recoveryIntervalSeconds", "followPollSeconds", "followChunkKB" };
    const std::string missing = MissingOf(kTe6Recovery, "editor.text.");
    INFO(missing);
    CHECK(missing.empty());
    CHECK(AsInteger(Test::RegisteredDefault("editor.text.recoveryIntervalSeconds")) == 30);
    // R3-11: the three Dev rows are compiled out of Dist; InThisBuild proves that there.
    if (Test::InThisBuild("editor.text.recoveryMaxMB")) CHECK(AsInteger(Test::RegisteredDefault("editor.text.recoveryMaxMB")) == 16);
    if (Test::InThisBuild("editor.text.followChunkKB")) CHECK(AsInteger(Test::RegisteredDefault("editor.text.followChunkKB")) == 4096);
    if (Test::InThisBuild("editor.text.followPollSeconds")) Test::RequireDefault("editor.text.followPollSeconds", CVarValue::Float64(0.25));
    for (std::string_view field : { std::string_view("recoveryMaxMB"), std::string_view("followPollSeconds"), std::string_view("followChunkKB") })
    {
        const std::string name = "editor.text." + std::string(field);
        INFO(name);
        if (!Test::InThisBuild(name)) continue;
        const std::optional<CVarDescInfo> d = CVarRegistry::Get().Describe(name);
        REQUIRE(d.has_value());
        CHECK(HasFlag(d->flags, CVarFlags::Dev));
    }
}

// View-state rows (CANON A12): TE6-16 registers rememberViewState and
// viewStateMaxFiles and removes the "." from this tag. TE6-16 trails GATE-1, so
// this case may still be hidden at the gate.
TEST_CASE("text settings contract: the view-state names TE6 registers", "[text-settings][.te6-viewstate-contract]")
{
    constexpr std::string_view kTe6ViewState[] = { "rememberViewState", "viewStateMaxFiles" };
    const std::string missing = MissingOf(kTe6ViewState, "editor.text.");
    INFO(missing);
    CHECK(missing.empty());
    Test::RequireDefault("editor.text.rememberViewState", CVarValue::Bool(true));
    Test::SkipIfCompiledOut("editor.text.viewStateMaxFiles");   // R3-11: a Dev limit; the rest of the case is about it
    CHECK(AsInteger(Test::RegisteredDefault("editor.text.viewStateMaxFiles")) == 1000);
    const std::optional<CVarDescInfo> d = CVarRegistry::Get().Describe("editor.text.viewStateMaxFiles");
    REQUIRE(d.has_value());
    CHECK(HasFlag(d->flags, CVarFlags::Dev));
}

// TE5d removes the "." from this tag when the vim settings land: the vim group
// of s8 (s6.4, s6.1, s5.5) is the same contract, owned by the vim chunk.
TEST_CASE("text settings contract: the editor.text.vim.* group of spec s8 is registered", "[text-settings][.vim-contract]")
{
    constexpr std::string_view kVim[] = {
        "enabled", "ignorecase", "smartcase", "hlsearch", "incsearch", "wrapscan", "gdefault", "timeoutlen", "scrolloff",
        "startofline", "nrformats", "yankToEol", "leader", "handleCtrlKeys", "useSystemClipboard", "remaps", "persistState",
        "latinLettersInNormal",
    };
    const std::string missing = MissingOf(kVim, "editor.text.vim.");
    INFO(missing);
    CHECK(missing.empty());
}
