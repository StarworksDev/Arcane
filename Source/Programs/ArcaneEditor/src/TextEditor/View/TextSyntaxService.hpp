#pragma once

// The editor's one syntax service (text editor spec s4): the grammar
// registry over the engine/project/plugin search path, the shared highlight
// worker, the UI thread's PCRE2 state, the theme's ScopeMap, Problems rows,
// and live reload of grammar files.

#include <Arcane/Text/Syntax/GrammarRegistry.hpp>
#include <Arcane/Text/Syntax/HighlightCache.hpp>
#include <Arcane/Text/Syntax/HighlightWorker.hpp>
#include <Arcane/Text/Syntax/Scope.hpp>
#include <Arcane/Text/Syntax/SyntaxLimits.hpp>
#include "Widgets/EditorTheme.hpp"

#include <Arcane/Base/Diagnostics.hpp>

#include <filesystem>
#include <memory>
#include <string>
#include <string_view>

namespace Arcane { class Project; }

namespace Arcane::Editor
{
    [[nodiscard]] Arcane::Diagnostic ToDiagnostic(const Arcane::Text::GrammarProblem& problem);
    [[nodiscard]] std::filesystem::path EngineSyntaxDir();   // <exe dir>/data/Syntaxes

    class TextSyntaxService
    {
    public:
        TextSyntaxService();   // EngineSyntaxDir(), a ThreadedHighlightExecutor
        TextSyntaxService(std::unique_ptr<Arcane::Text::IHighlightExecutor> executor, std::filesystem::path engineDir);
        ~TextSyntaxService();
        TextSyntaxService(const TextSyntaxService&)            = delete;
        TextSyntaxService& operator=(const TextSyntaxService&) = delete;

        // Engine dir, then <root>/Config/Syntaxes, then each active plugin root's Syntaxes/ (spec s4.1); reloads.
        void SetProject(const Arcane::Project* project);
        // Once per frame: regex limits, regex-limit Problems rows, ScopeMap rebuild, grammar-file poll.
        void Tick(double editorClockSeconds);
        void NotifySaved(const std::filesystem::path& file);

        [[nodiscard]] Arcane::Text::GrammarRegistry& Registry() noexcept { return m_registry; }
        [[nodiscard]] Arcane::Text::ScopeMap& Styles() noexcept { return m_styles; }
        [[nodiscard]] std::uint64_t StylesGeneration() const noexcept { return m_stylesGeneration; }
        [[nodiscard]] Arcane::Text::SyntaxLimits Limits() const;
        [[nodiscard]] Arcane::Text::GrammarSnapshot DetectFor(const std::filesystem::path& file, std::string_view firstLine) const;
        [[nodiscard]] std::unique_ptr<Arcane::Text::HighlightCache> CreateCache(const Arcane::Text::IHighlightText& text,
                                                                                Arcane::Text::GrammarSnapshot grammar);

    private:
        void RebuildStylesIfChanged();

        Arcane::Text::GrammarRegistry m_registry;
        std::unique_ptr<Arcane::Text::IHighlightExecutor> m_executor;
        Arcane::Text::MatchScratch m_uiScratch{ Arcane::Text::RegexLimits{} };
        Arcane::Text::ScopeMap m_styles;
        std::string m_appliedRules;
        Theme::Palette m_appliedPalette{};
        bool m_stylesBuilt = false;
        std::uint64_t m_stylesGeneration = 0;
        std::filesystem::path m_engineDir;
        double m_nextPoll = 0.0;
    };
}
