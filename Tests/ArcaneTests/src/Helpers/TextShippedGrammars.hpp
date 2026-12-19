#pragma once

// The repo's data/Syntaxes grammars, loaded once per test run, and the
// per-grammar checks every grammar task uses (spec s4.7, s11.2).

#include "Helpers/ConstantScan.hpp"   // RepoRoot()
#include <Arcane/Text/Syntax/GrammarRegistry.hpp>
#include <Arcane/Text/Syntax/ScopeTest.hpp>

#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <string>

namespace Arcane::Test
{
    struct ShippedGrammarSet
    {
        Arcane::Text::GrammarRegistry registry;
        std::map<std::string, std::vector<Arcane::Text::GrammarProblem>> problems;
        ShippedGrammarSet()
        {
            registry.SetProblemSink([this](std::string_view key, std::span<const Arcane::Text::GrammarProblem> rows) {
                if (rows.empty()) problems.erase(std::string(key));
                else problems[std::string(key)].assign(rows.begin(), rows.end());
            });
            registry.SetSearchDirs({ { RepoRoot() / "data" / "Syntaxes", Arcane::Text::GrammarOrigin::Engine } });
            registry.Reload();
        }
    };

    inline ShippedGrammarSet& ShippedGrammars()
    {
        static ShippedGrammarSet set;
        return set;
    }

    inline void RequireScopeTest(std::string_view sampleFile)
    {
        const std::filesystem::path path = RepoRoot() / "data" / "Syntaxes" / "tests" / std::string(sampleFile);
        std::ifstream in(path, std::ios::binary);
        INFO(path.generic_string());
        REQUIRE(in.good());
        const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        Arcane::Text::MatchScratch scratch{ Arcane::Text::RegexLimits{} };
        const Arcane::Text::ScopeTestResult r = Arcane::Text::RunScopeTest(text, ShippedGrammars().registry, scratch);
        INFO(r.Report());
        CHECK(r.Passed());
    }

    inline void RequireNoGrammarProblems(std::string_view grammarFile)
    {
        const std::string key = "text.grammar:" + (RepoRoot() / "data" / "Syntaxes" / std::string(grammarFile)).generic_string();
        const auto& p = ShippedGrammars().problems;
        INFO(key);
        CHECK(ShippedGrammars().registry.Names().size() > 1u);   // the directory held at least one grammar
        if (const auto it = p.find(key); it != p.end())
            for (const auto& row : it->second)
            {
                INFO(row.rulePath + ": " + row.message);
                CHECK(false);
            }
    }
}
