#include <catch2/catch_test_macros.hpp>

#include "Helpers/SettingsSweep.hpp"
#include "Helpers/TestEnvironment.hpp"
#include "Panels/DiagnosticStore.hpp"
#include "TextEditor/View/TextSyntaxService.hpp"
#include <Arcane/Text/Syntax/HighlightWorker.hpp>
#include "Settings/SyntaxThemeSettings.hpp"
#include "Widgets/EditorTheme.hpp"
#include "Helpers/TextHighlightFixtures.hpp"

#include <fstream>

using namespace Arcane;
namespace fs = std::filesystem;

namespace
{
    void Write(const fs::path& p, std::string_view text)
    {
        fs::create_directories(p.parent_path());
        std::ofstream out(p, std::ios::binary | std::ios::trunc);
        out << text;
    }

    constexpr std::string_view kGood = R"({"format":"arcsyntax","version":1,"name":"Test","scope":"source.t","files":[".tst"],
        "patterns":[{"match":"//.*$","scope":"comment.line.t"},{"match":"[0-9]+","scope":"constant.numeric.t"}]})";
}

TEST_CASE("ToDiagnostic: grammar problems become Problems rows", "[text-view]")
{
    Text::GrammarProblem p{ Text::GrammarProblem::Kind::Invalid, "D:/p/Config/Syntaxes/Json.arcsyntax", "JSON", "patterns[2].end", "missing )" };
    Diagnostic d = Editor::ToDiagnostic(p);
    CHECK(d.severity == DiagSeverity::Error);
    CHECK(d.code == "text.grammar.invalid");
    CHECK(d.message == "JSON (patterns[2].end): missing )");
    CHECK(d.locator.kind == DiagLocator::Kind::File);
    CHECK(d.locator.file == "D:/p/Config/Syntaxes/Json.arcsyntax");
    p.kind = Text::GrammarProblem::Kind::EmbedMissing;
    CHECK(Editor::ToDiagnostic(p).severity == DiagSeverity::Warning);
    CHECK(Editor::ToDiagnostic(p).code == "text.grammar.embed");
    p.kind = Text::GrammarProblem::Kind::RegexLimit;
    CHECK(Editor::ToDiagnostic(p).code == "text.grammar.regexLimit");
    CHECK(Editor::ToDiagnostic(p).locator.kind == DiagLocator::Kind::None);
}

TEST_CASE("TextSyntaxService: detection, a working cache, built-in syntax colours", "[text-view]")
{
    Test::TempDir dir("syntax_service");
    Write(dir.path / "engine" / "Test.arcsyntax", kGood);
    auto exec = std::make_unique<Text::ManualHighlightExecutor>();
    Editor::TextSyntaxService svc(std::move(exec), dir.path / "engine");
    const Text::GrammarSnapshot g = svc.DetectFor("a.tst", "");
    REQUIRE(g->Name() == "Test");
    Test::FakeHighlightText text("12 // c");
    auto cache = svc.CreateCache(text, g);
    cache->BeginFrame(0, 0);
    const Text::LineTokens* row = cache->Line(0);   // the default syncCatchUpLines (200) covers row 0
    REQUIRE(row != nullptr);
    const auto commentId = svc.Registry().Scopes().Find("comment.line.t");
    REQUIRE(commentId.has_value());
    const Text::ScopeStyle& s = svc.Styles().Style(*commentId);
    CHECK(s.hasColor);
    CHECK(s.italic);   // the built-in default: comment = textDim italic (no theme syntax block set)
    CHECK(s.color == ImGui::ColorConvertFloat4ToU32(Editor::Theme::Live().textDim));
}

TEST_CASE("TextSyntaxService: the remembered language wins detection", "[text-view]")
{
    Test::TempDir dir("syntax_service_lang");
    Write(dir.path / "engine" / "Test.arcsyntax", kGood);
    Editor::TextSyntaxService svc(std::make_unique<Text::ManualHighlightExecutor>(), dir.path / "engine");
    CHECK(svc.DetectFor("x.foo", "")->Name() == "Plain Text");
    Test::ScopedCodeRung rung("editor.text.languageByExtension", CVarValue::String(".foo=Test"));
    CHECK(svc.DetectFor("x.foo", "")->Name() == "Test");
}

TEST_CASE("TextSyntaxService: saving a grammar reloads it; a broken one raises a Problems row", "[text-view]")
{
    Test::TempDir dir("syntax_service_reload");
    const fs::path file = dir.path / "engine" / "Test.arcsyntax";
    Write(file, kGood);
    Editor::DiagnosticStore store;
    store.InstallAsEngineSink();
    Editor::TextSyntaxService svc(std::make_unique<Text::ManualHighlightExecutor>(), dir.path / "engine");
    const std::uint64_t gen = svc.Registry().Generation();
    Write(file, R"({"format":"arcsyntax","version":1,"name":"Test","scope":"source.t","files":[".tst"],"patterns":[{"match":"(bad"}]})");
    svc.NotifySaved(file);
    CHECK(svc.Registry().Generation() > gen);
    CHECK(svc.Registry().Find("Test") == svc.Registry().PlainText());
    bool found = false;
    for (const Diagnostic& d : store.Snapshot()) found |= d.code == "text.grammar.invalid";
    CHECK(found);
    Write(file, kGood);
    svc.NotifySaved(file);
    found = false;
    for (const Diagnostic& d : store.Snapshot()) found |= d.code == "text.grammar.invalid";
    CHECK_FALSE(found);   // fixed: retracted
    store.UninstallEngineSink();
}

TEST_CASE("TextSyntaxService: the ScopeMap follows editor.theme.syntax.rules", "[text-view]")
{
    Test::TempDir dir("syntax_service_theme");
    Write(dir.path / "engine" / "Test.arcsyntax", kGood);
    Editor::TextSyntaxService svc(std::make_unique<Text::ManualHighlightExecutor>(), dir.path / "engine");
    const auto num = *svc.Registry().Scopes().Find("constant.numeric.t");
    const std::uint64_t gen = svc.StylesGeneration();
    Test::ScopedCodeRung rung("editor.theme.syntax.rules", CVarValue::String(R"({"constant":{"color":"#102030ff"}})"));
    svc.Tick(0.0);
    CHECK(svc.StylesGeneration() > gen);
    CHECK(svc.Styles().Style(num).color == IM_COL32(0x10, 0x20, 0x30, 0xff));
}
