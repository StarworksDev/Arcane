// TE7-16 / TE7-17: the C and C++ grammar files' metadata (text editor spec
// s4.7). Their highlighting is pinned by data/Syntaxes/tests/syntax_test_c.c
// and syntax_test_cpp.cpp, which the [text-grammar-c] / [text-grammar-cpp]
// cases in GrammarScopeTests.cpp run through TE3-20's RequireScopeTest.
#include <catch2/catch_test_macros.hpp>

#include "Helpers/ReferenceProjectDir.hpp"

#include <Json.hpp>   // nlohmann::json (vendored as ThirdParty/nlohmann/Json.hpp)

#include <filesystem>
#include <fstream>
#include <set>
#include <string>
#include <vector>

namespace fs = std::filesystem;

namespace
{
    nlohmann::json LoadGrammar(const char* file)
    {
        const fs::path p = Arcane::Test::FindReferenceProjectDir().parent_path() / "data" / "Syntaxes" / file;
        std::ifstream in(p);
        REQUIRE(in.good());
        return nlohmann::json::parse(in);
    }

    // The `end` of every region that begins with a plain " or ' (finding 7.14:
    // each must also end at the end of the line).
    std::vector<std::string> QuoteRegionEnds(const nlohmann::json& g)
    {
        std::vector<std::string> out;
        for (const nlohmann::json& rule : g["patterns"])
            if (rule.contains("begin") && (rule["begin"] == "\"" || rule["begin"] == "'"))
                out.push_back(rule["end"].get<std::string>());
        return out;
    }

    // No word may carry two keyword scopes in one rule (a typo would make the
    // colour depend on map order).
    void CheckKeywordTablesDisjoint(const nlohmann::json& g)
    {
        for (const nlohmann::json& rule : g["patterns"])
        {
            if (!rule.contains("keywords"))
                continue;
            std::set<std::string> seen;
            for (const auto& [scope, words] : rule["keywords"].items())
                for (const nlohmann::json& w : words)
                {
                    INFO(scope << " " << w.get<std::string>());
                    CHECK(seen.insert(w.get<std::string>()).second);
                }
        }
    }
}

TEST_CASE("C grammar: name, scope, .c only, lite-xl notice, both comment forms", "[text-grammar-c][text-syntax-data]")
{
    const nlohmann::json g = LoadGrammar("C.arcsyntax");
    CHECK(g["format"] == "arcsyntax");
    CHECK(g["name"] == "C");
    CHECK(g["scope"] == "source.c");
    CHECK(g["files"] == nlohmann::json::array({ ".c" }));
    CHECK(g["notice"].get<std::string>().find("lite-xl data/plugins/language_c.lua (MIT License") != std::string::npos);
    CHECK(g["comment"]["line"] == "//");
    CHECK(g["comment"]["block"] == nlohmann::json::array({ "/*", "*/" }));
    CHECK(g["lineLocal"] == false);
    CHECK(g["patterns"].size() == 31u);
    CHECK(QuoteRegionEnds(g) == std::vector<std::string>{ "\"|$", "'|$" });   // 7.14: a string never runs past its line
    CheckKeywordTablesDisjoint(g);
}

TEST_CASE("C++ grammar: name, scope, the header and source extensions, lite-xl notice", "[text-grammar-cpp][text-syntax-data]")
{
    const nlohmann::json g = LoadGrammar("CPP.arcsyntax");
    CHECK(g["name"] == "C++");
    CHECK(g["scope"] == "source.cpp");
    CHECK(g["files"] == nlohmann::json::array({ ".cpp", ".cc", ".cxx", ".c++", ".h", ".hh", ".hpp", ".hxx", ".h++",
                                                ".inl", ".ino", ".cu", ".cuh" }));
    CHECK(g["notice"].get<std::string>().find("lite-xl data/plugins/language_cpp.lua (MIT License") != std::string::npos);
    CHECK(g["patterns"].size() == 41u);   // lite-xl's 39 + the two raw-string regions (7.14)
    CHECK(QuoteRegionEnds(g) == std::vector<std::string>{ "\"|$", "'|$" });
    std::size_t raw = 0;
    for (const nlohmann::json& rule : g["patterns"])
        raw += rule.value("scope", std::string()) == "string.quoted.raw.cpp" ? 1u : 0u;
    CHECK(raw == 2u);
    CheckKeywordTablesDisjoint(g);
}

TEST_CASE("No other shipped grammar claims a C or C++ extension", "[text-grammar-cpp][text-syntax-data]")
{
    const std::set<std::string> ours{ ".c", ".cpp", ".cc", ".cxx", ".c++", ".h", ".hh", ".hpp", ".hxx", ".h++",
                                      ".inl", ".ino", ".cu", ".cuh" };
    const fs::path dir = Arcane::Test::FindReferenceProjectDir().parent_path() / "data" / "Syntaxes";
    for (const auto& entry : fs::directory_iterator(dir))
    {
        if (entry.path().extension() != ".arcsyntax")
            continue;
        std::ifstream in(entry.path());
        const nlohmann::json g = nlohmann::json::parse(in);
        if (g["name"] == "C" || g["name"] == "C++")
            continue;
        for (const nlohmann::json& f : g.value("files", nlohmann::json::array()))
        {
            INFO(entry.path().filename().string() << " claims " << f.get<std::string>());
            CHECK_FALSE(ours.contains(f.get<std::string>()));
        }
    }
}
