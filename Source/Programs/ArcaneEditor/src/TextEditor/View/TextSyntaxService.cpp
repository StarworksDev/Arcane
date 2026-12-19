#include "TextEditor/View/TextSyntaxService.hpp"

#include "Project/ModuleBuild.hpp"
#include "Settings/AssetBrowserSettings.hpp"
#include "Settings/SyntaxThemeSettings.hpp"
#include <Arcane/Text/Syntax/LanguageOverrides.hpp>
#include "TextEditor/TextSettings.hpp"

#include <Arcane/Config/Settings.hpp>
#include <Arcane/Project/Project.hpp>

#include <cstring>
#include <vector>

namespace Arcane::Editor
{
    Arcane::Diagnostic ToDiagnostic(const Arcane::Text::GrammarProblem& p)
    {
        using Kind = Arcane::Text::GrammarProblem::Kind;
        Arcane::Diagnostic d;
        d.scope = Arcane::DiagScope::Project;
        switch (p.kind)
        {
            case Kind::Invalid:
                d.severity = Arcane::DiagSeverity::Error;
                d.code = "text.grammar.invalid";
                d.detail = p.grammar.empty() ? "The file is ignored." : "Files in this language open as Plain Text until it is fixed.";
                break;
            case Kind::EmbedMissing:
                d.severity = Arcane::DiagSeverity::Warning;
                d.code = "text.grammar.embed";
                d.detail = "That embedded region draws without highlighting.";
                break;
            case Kind::RegexLimit:
                d.severity = Arcane::DiagSeverity::Warning;
                d.code = "text.grammar.regexLimit";
                d.detail = "Lines where it happens draw partly unhighlighted.";
                break;
        }
        const std::string who = p.grammar.empty() ? std::filesystem::path(p.source).filename().string() : p.grammar;
        d.message = who + (p.rulePath.empty() ? std::string() : " (" + p.rulePath + ")") + ": " + p.message;
        if (p.kind != Kind::RegexLimit && !p.source.starts_with("plugin:")) d.locator = Arcane::DiagLocator::File(p.source);
        return d;
    }

    std::filesystem::path EngineSyntaxDir() { return ModuleBuild::ExeDir() / "data" / "Syntaxes"; }

    TextSyntaxService::TextSyntaxService()
        : TextSyntaxService(std::make_unique<Arcane::Text::ThreadedHighlightExecutor>(), EngineSyntaxDir())
    {
    }

    TextSyntaxService::TextSyntaxService(std::unique_ptr<Arcane::Text::IHighlightExecutor> executor, std::filesystem::path engineDir)
        : m_executor(std::move(executor)), m_engineDir(std::move(engineDir))
    {
        m_registry.SetProblemSink([](std::string_view key, std::span<const Arcane::Text::GrammarProblem> rows) {
            std::vector<Arcane::Diagnostic> diags;
            diags.reserve(rows.size());
            for (const Arcane::Text::GrammarProblem& p : rows) diags.push_back(ToDiagnostic(p));
            Arcane::Diagnostics::Publish(key, diags);
        });
        SetProject(nullptr);
        RebuildStylesIfChanged();
    }

    TextSyntaxService::~TextSyntaxService() = default;

    void TextSyntaxService::SetProject(const Arcane::Project* project)
    {
        std::vector<Arcane::Text::GrammarSearchDir> dirs{ { m_engineDir, Arcane::Text::GrammarOrigin::Engine } };
        if (project)
        {
            dirs.push_back({ project->Root() / "Config" / "Syntaxes", Arcane::Text::GrammarOrigin::Project });
            for (const std::filesystem::path& plugin : project->ActivePluginRoots())
                dirs.push_back({ plugin / "Syntaxes", Arcane::Text::GrammarOrigin::Plugin });
        }
        m_registry.SetSearchDirs(std::move(dirs));
        m_registry.Reload();
    }

    Arcane::Text::SyntaxLimits TextSyntaxService::Limits() const { return ToSyntaxLimits(Arcane::Settings<TextSettings>()); }

    void TextSyntaxService::Tick(double editorClockSeconds)
    {
        m_uiScratch.SetLimits(Limits().regex);
        m_registry.PumpProblems();
        RebuildStylesIfChanged();
        if (editorClockSeconds >= m_nextPoll)
        {
            m_nextPoll = editorClockSeconds + Arcane::Settings<AssetBrowserSettings>().watchPollSeconds;   // the asset-watch cadence
            m_registry.PollChanges();
        }
    }

    void TextSyntaxService::NotifySaved(const std::filesystem::path& file) { m_registry.NotifySaved(file); }

    Arcane::Text::GrammarSnapshot TextSyntaxService::DetectFor(const std::filesystem::path& file, std::string_view firstLine) const
    {
        const std::vector<Arcane::Text::LanguageOverride> overrides =
            Arcane::Text::ParseLanguageOverrides(Arcane::Settings<TextSettings>().languageByExtension);
        return m_registry.Detect(file, firstLine, overrides);
    }

    std::unique_ptr<Arcane::Text::HighlightCache> TextSyntaxService::CreateCache(const Arcane::Text::IHighlightText& text,
                                                                                 Arcane::Text::GrammarSnapshot grammar)
    {
        Arcane::Text::HighlightCache::Services services;
        services.uiScratch = &m_uiScratch;
        services.executor = m_executor.get();
        services.problems = &m_registry;
        return std::make_unique<Arcane::Text::HighlightCache>(text, std::move(grammar), std::move(services), Limits());
    }

    void TextSyntaxService::RebuildStylesIfChanged()
    {
        const std::string& rules = Arcane::Settings<EditorSyntaxThemeSettings>().rules;
        const Theme::Palette& palette = Theme::Live();
        if (m_stylesBuilt && rules == m_appliedRules && std::memcmp(&palette, &m_appliedPalette, sizeof palette) == 0) return;
        m_styles = Arcane::Text::ScopeMap(m_registry.Scopes(), ActiveSyntaxRules(rules, palette));
        m_appliedRules = rules;
        m_appliedPalette = palette;
        m_stylesBuilt = true;
        ++m_stylesGeneration;
    }
}
