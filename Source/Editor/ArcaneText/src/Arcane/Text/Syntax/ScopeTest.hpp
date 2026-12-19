#pragma once

// Grammar scope tests (spec s11.2): a sample file of the language with
// interleaved assertion lines; see the TE3-20 task text for the format.

#include <Arcane/Modules/ArcaneTextApi.hpp>
#include <Arcane/Text/Syntax/GrammarRegistry.hpp>
#include <Arcane/Text/Syntax/Regex.hpp>

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace Arcane::Text
{
    struct ScopeTestFailure
    {
        std::uint32_t fileLine = 0;     // 1-based line of the assertion in the sample
        std::uint32_t sourceLine = 0;   // 1-based line of the source it asserts on
        std::uint32_t column = 0;       // byte column
        std::string expected;
        std::string actual;
        std::string note;               // "malformed", "column past the end", ...
    };

    struct ARC_TEXT_API ScopeTestResult
    {
        std::string grammar;
        std::size_t assertions = 0;
        std::vector<ScopeTestFailure> failures;
        std::string error;
        [[nodiscard]] bool Passed() const noexcept { return error.empty() && failures.empty() && assertions > 0; }
        [[nodiscard]] std::string Report() const;
    };

    [[nodiscard]] ARC_TEXT_API ScopeTestResult RunScopeTest(std::string_view fileText, const GrammarRegistry& registry, MatchScratch& scratch);
}
