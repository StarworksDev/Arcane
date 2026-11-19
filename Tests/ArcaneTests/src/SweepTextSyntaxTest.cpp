// TE3-3: editor.text.* syntax rows (spec s3.5, s4.2, s4.4, s8). The budget and
// regex-limit defaults are provisional until TE3-32 measures them; this file is
// updated with the measured values.

#include <catch2/catch_test_macros.hpp>
#include "Helpers/SettingsSweep.hpp"
#include "TextEditor/TextSettings.hpp"

#include <Arcane/Config/CVarRegistry.hpp>
#include <Arcane/Config/Settings.hpp>

using namespace Arcane;

TEST_CASE("sweep: editor.text syntax defaults are the declared values", "[sweep][text]")
{
    const Editor::TextSettings s{};
    CHECK(s.syntaxMaxMB == 32u);
    CHECK(s.longLineMaxBytes == 65536u);
    CHECK(s.tokenizeLineBudgetUs == 2000u);
    CHECK(s.highlightFrameBudgetMs == 4u);
    CHECK(s.syncCatchUpLines == 200u);
    CHECK(s.syncCatchUpBudgetUs == 2000u);
    CHECK(s.regexMatchLimit == 1000000u);
    CHECK(s.regexDepthLimit == 10000u);
    CHECK(s.bracketScanMaxLines == 10000u);
    CHECK(s.languageByExtension.empty());

    Test::RequireDefault("editor.text.syntaxMaxMB", CVarValue::UInt32(32));
    Test::RequireDefault("editor.text.longLineMaxBytes", CVarValue::UInt32(65536));
    Test::RequireDefault("editor.text.tokenizeLineBudgetUs", CVarValue::UInt32(2000));
    Test::RequireDefault("editor.text.highlightFrameBudgetMs", CVarValue::UInt32(4));
    Test::RequireDefault("editor.text.syncCatchUpLines", CVarValue::UInt32(200));
    Test::RequireDefault("editor.text.syncCatchUpBudgetUs", CVarValue::UInt32(2000));
    Test::RequireDefault("editor.text.regexMatchLimit", CVarValue::UInt32(1000000));
    Test::RequireDefault("editor.text.regexDepthLimit", CVarValue::UInt32(10000));
    Test::RequireDefault("editor.text.bracketScanMaxLines", CVarValue::UInt32(10000));
    Test::RequireDefault("editor.text.languageByExtension", CVarValue::String(""));
}

TEST_CASE("sweep: budgets and limits are Dev rows; the language map is a user row", "[sweep][text]")
{
    for (const char* name : { "editor.text.tokenizeLineBudgetUs", "editor.text.highlightFrameBudgetMs",
                              "editor.text.syncCatchUpBudgetUs", "editor.text.syncCatchUpLines",
                              "editor.text.regexMatchLimit", "editor.text.regexDepthLimit",
                              "editor.text.bracketScanMaxLines", "editor.text.syntaxMaxMB",
                              "editor.text.longLineMaxBytes" })
    {
        if (!Test::InThisBuild(name)) continue;   // Dist compiles Dev rows out (Helpers/SettingsSweep.hpp)
        const auto e = CVarRegistry::Get().Explain(name);
        INFO(name);
        REQUIRE(e.has_value());
        CHECK(HasFlag(e->flags, CVarFlags::Dev));
    }
    const auto lang = CVarRegistry::Get().Explain("editor.text.languageByExtension");
    REQUIRE(lang.has_value());
    CHECK_FALSE(HasFlag(lang->flags, CVarFlags::Dev));
}

TEST_CASE("sweep: ToSyntaxLimits clamps a hand-built frame budget instead of wrapping", "[sweep][text]")
{
    Editor::TextSettings s{};
    s.highlightFrameBudgetMs = 4294968u;   // * 1000 > UINT32_MAX: a 32-bit product would wrap to 704
    CHECK(Editor::ToSyntaxLimits(s).highlightFrameBudgetUs == 0xFFFFFFFFu);
    s.highlightFrameBudgetMs = 50u;        // the Range's top converts exactly
    CHECK(Editor::ToSyntaxLimits(s).highlightFrameBudgetUs == 50000u);
}

TEST_CASE("sweep: ToSyntaxLimits converts units and honours a non-default value", "[sweep][text]")
{
    Test::SkipIfCompiledOut("editor.text.syntaxMaxMB");   // a Dev row: absent in Dist
    Test::ScopedCodeLayer layer;
    {
        const Text::SyntaxLimits d = Editor::ToSyntaxLimits(Editor::TextSettings{});
        CHECK(d.syntaxMaxBytes == 32ull << 20);
        CHECK(d.highlightFrameBudgetUs == 4000u);
        CHECK(d.regex.matchLimit == 1000000u);
    }
    REQUIRE(CVarRegistry::Get().Set(CVarRegistry::Get().Find("editor.text.syntaxMaxMB"), CVarValue::UInt32(8), SetBy::Code)
            == SetResult::Applied);
    CVarRegistry::Get().PublishImmediate();
    CHECK(Editor::ToSyntaxLimits(Settings<Editor::TextSettings>()).syntaxMaxBytes == 8ull << 20);
}

// TE4-8 fix round 2: the find worker's Count slice is a byte budget, a Dev row. The default is
// PROVISIONAL (reasoned, not measured); TE6-19/20 measure it in Release and update this case.
TEST_CASE("sweep: editor.text.searchCountSliceBytes is a provisional Dev byte budget", "[sweep][text]")
{
    const Editor::TextSettings s{};
    CHECK(s.searchCountSliceBytes == 1048576u);
    Test::RequireDefault("editor.text.searchCountSliceBytes", CVarValue::UInt32(1048576));
    if (Test::InThisBuild("editor.text.searchCountSliceBytes"))
    {
        const auto e = CVarRegistry::Get().Explain("editor.text.searchCountSliceBytes");
        REQUIRE(e.has_value());
        CHECK(HasFlag(e->flags, CVarFlags::Dev));
        const auto meta = CVarRegistry::Get().Metadata(CVarRegistry::Get().Find("editor.text.searchCountSliceBytes"));
        REQUIRE(meta.has_value());
        REQUIRE(meta->min.has_value());
        REQUIRE(meta->max.has_value());
        CHECK(meta->min->AsUInt32() == 4096u);
        CHECK(meta->max->AsUInt32() == 268435456u);
        CHECK(meta->min->AsUInt32() <= s.searchCountSliceBytes);
        CHECK(s.searchCountSliceBytes <= meta->max->AsUInt32());
    }
}
