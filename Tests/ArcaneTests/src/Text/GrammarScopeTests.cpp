// The v1 grammars (spec s4.7): each loads from data/Syntaxes without a
// Problems row, passes its scope-test sample (spec s11.2), and is detected
// for its files. One TEST_CASE per grammar task (TE3-21..TE3-29).

#include <catch2/catch_test_macros.hpp>

#include "Helpers/TextShippedGrammars.hpp"
#include <Arcane/Text/Syntax/Regex.hpp>
#include <Arcane/Text/Syntax/StateTable.hpp>
#include <Arcane/Text/Syntax/Tokenizer.hpp>

#include <bitset>
#include <cctype>
#include <filesystem>
#include <map>
#include <string>
#include <vector>

using namespace Arcane::Test;

TEST_CASE("Grammar JSON: loads clean, passes its scope test, claims the Arcane JSON assets", "[text-grammar-json][text-syntax-data]")
{
    RequireNoGrammarProblems("JSON.arcsyntax");
    RequireScopeTest("syntax_test_json.json");
    auto& reg = ShippedGrammars().registry;
    for (const char* f : { "a.json", "b.jsonc", "c.arcmat", "d.arcproj", "e.arcscene", "f.arctheme", "g.arcsyntax",
                           "h.arcmesh", "i.arcsprite", "j.arcinput", "k.arcdiag", "l.arcplugin", "m.meta", "n.arcmodule" })
    {
        INFO(f);
        CHECK(reg.Detect(f, "", {})->Name() == "JSON");
    }
    CHECK(reg.Detect("data.unknownext", "  { \"a\": 1 }", {})->Name() == "JSON");   // firstLine
    for (const char* first : { "{", "[", "{}", "[]", "[1, 2]", "[{\"a\": 1}]", "[\"x\"]", "[-1.5e3]", "[true, false]" })
    {
        INFO(first);
        CHECK(reg.Detect("data.unknownext", first, {})->Name() == "JSON");
    }
    // Not JSON (finding 3.8): a bracket that does not open a JSON value. JSON sorts after "ArcaneLog" in
    // data/Syntaxes, so its firstLine is tried first and must not claim log headers or INI sections.
    for (const char* first : { "[2026-10-06 03:34:40.034] [Arcane] [info] DRED enabled", "[03:34:40.611] [Arcane] [critical] x",
                               "[Section]", "[section.sub]", "{x" })
    {
        INFO(first);
        CHECK(reg.Detect("data.unknownext", first, {})->Name() != "JSON");
    }
}

TEST_CASE("Grammar Plain Text and INI: load clean, pass their scope tests, line-local", "[text-grammar-ini][text-syntax-data]")
{
    RequireNoGrammarProblems("PlainText.arcsyntax");
    RequireNoGrammarProblems("INI.arcsyntax");
    RequireScopeTest("syntax_test_plaintext.txt");
    RequireScopeTest("syntax_test_ini.ini");
    auto& reg = ShippedGrammars().registry;
    CHECK(reg.PlainText()->Name() == "Plain Text");
    CHECK(reg.Detect("notes.txt", "", {})->Name() == "Plain Text");
    REQUIRE(reg.Find("INI") != nullptr);
    CHECK(reg.Find("INI")->LineLocal());
    for (const char* f : { "a.ini", "b.cfg", "c.conf", ".editorconfig" })
    {
        INFO(f);
        CHECK(reg.Detect(f, "", {})->Name() == "INI");
    }
}

TEST_CASE("Grammar Arcane Log: loads clean, passes its scope test, line-local, detected by extension and first line", "[text-grammar-log][text-syntax-data]")
{
    RequireNoGrammarProblems("ArcaneLog.arcsyntax");
    RequireScopeTest("syntax_test_arcanelog.log");
    auto& reg = ShippedGrammars().registry;
    REQUIRE(reg.Find("Arcane Log") != nullptr);
    CHECK(reg.Find("Arcane Log")->LineLocal());
    CHECK(reg.Detect("Saved/Logs/ArcaneEditor.log", "", {})->Name() == "Arcane Log");
    // Regression (finding 3.8): JSON's firstLine is tried before this one (later search entry) and must not claim these.
    CHECK(reg.Detect("capture.out", "[2026-10-06 03:34:40.034] [Arcane] [info] DRED enabled", {})->Name() == "Arcane Log");
    CHECK(reg.Detect("capture.out", "[03:34:40.034] [Arcane] [info] x", {})->Name() == "Arcane Log");
    CHECK(reg.Detect("capture.out", "[Section]", {})->Name() == "Plain Text");   // an INI section is neither log nor JSON
}

TEST_CASE("Grammar HLSL: loads clean, passes its scope test, marks #pragma region folds", "[text-grammar-hlsl][text-syntax-data]")
{
    RequireNoGrammarProblems("HLSL.arcsyntax");
    RequireScopeTest("syntax_test_hlsl.hlsl");
    auto& reg = ShippedGrammars().registry;
    for (const char* f : { "a.hlsl", "b.hlsli", "c.fx" }) CHECK(reg.Detect(f, "", {})->Name() == "HLSL");
    REQUIRE(reg.Find("HLSL") != nullptr);
    REQUIRE(reg.Find("HLSL")->Rules().FoldBegin() != nullptr);
    Arcane::Text::StateTable states;
    Arcane::Text::MatchScratch scratch{ Arcane::Text::RegexLimits{} };
    Arcane::Text::Tokenizer t(*reg.Find("HLSL"), states, scratch);
    CHECK(t.TokenizeLine("#pragma region Lighting", Arcane::Text::StateTable::kRoot).foldMarker == Arcane::Text::FoldMarker::Begin);
    CHECK(t.TokenizeLine("  #pragma endregion", Arcane::Text::StateTable::kRoot).foldMarker == Arcane::Text::FoldMarker::End);
}

TEST_CASE("Grammar Lua: loads clean, passes its scope test, carries the lite-xl notice", "[text-grammar-lua][text-syntax-data]")
{
    RequireNoGrammarProblems("Lua.arcsyntax");
    RequireScopeTest("syntax_test_lua.lua");
    auto& reg = ShippedGrammars().registry;
    CHECK(reg.Detect("premake5.lua", "", {})->Name() == "Lua");
    CHECK(reg.Detect("tool", "#!/usr/bin/env lua", {})->Name() == "Lua");
    REQUIRE(reg.Find("Lua") != nullptr);
    CHECK(reg.Find("Lua")->Rules().Desc().notice.find("lite-xl") != std::string::npos);
    CHECK(std::filesystem::exists(RepoRoot() / "data" / "Syntaxes" / "NOTICE-lite-xl.txt"));
}

TEST_CASE("Grammar TOML and YAML: load clean and pass their scope tests", "[text-grammar-toml][text-syntax-data]")
{
    RequireNoGrammarProblems("TOML.arcsyntax");
    RequireNoGrammarProblems("YAML.arcsyntax");
    RequireScopeTest("syntax_test_toml.toml");
    RequireScopeTest("syntax_test_yaml.yaml");
    auto& reg = ShippedGrammars().registry;
    CHECK(reg.Detect("Cargo.toml", "", {})->Name() == "TOML");
    CHECK(reg.Detect("ci.yml", "", {})->Name() == "YAML");
    CHECK(reg.Detect("ci.yaml", "", {})->Name() == "YAML");
    CHECK(reg.Detect("spec.unknownext", "%YAML 1.2", {})->Name() == "YAML");
    REQUIRE(reg.Find("YAML") != nullptr);

    // The key rules stay linear on long values (finding 3.10). An unanchored lazy key rule costs ~L^2/2 steps
    // on a 16 KiB prose value (~10^8) and hits a 1M match limit; the anchored ones cost a few steps per byte.
    std::string prose;
    while (prose.size() < 16384) prose += "the quick brown fox jumps over the lazy dog with its friends. ";
    Arcane::Text::MatchScratch scratch{ Arcane::Text::RegexLimits{ 1000000, 0 } };
    Arcane::Text::StateTable states;
    Arcane::Text::Tokenizer t(*reg.Find("YAML"), states, scratch);
    for (const std::string& line : { "description: " + prose, "  - item: " + prose, "map: {a: 1, note: " + prose + ", b: 2}" })
    {
        const Arcane::Text::LineTokens tokens = t.TokenizeLine(line, Arcane::Text::StateTable::kRoot);
        CHECK_FALSE(tokens.runs.empty());
    }
    CHECK(scratch.LimitHits() == 0u);
}

TEST_CASE("Grammar XML: loads clean, passes its scope test, claims the MSBuild family", "[text-grammar-xml][text-syntax-data]")
{
    RequireNoGrammarProblems("XML.arcsyntax");
    RequireScopeTest("syntax_test_xml.xml");
    auto& reg = ShippedGrammars().registry;
    for (const char* f : { "a.xml", "b.vcxproj", "c.slnx", "d.svg", "e.natvis" })
    {
        INFO(f);
        CHECK(reg.Detect(f, "", {})->Name() == "XML");
    }
    CHECK(reg.Detect("out.unknownext", "<?xml version=\"1.0\"?>", {})->Name() == "XML");
}

TEST_CASE("Grammar Batch, PowerShell and Shell: load clean and pass their scope tests", "[text-grammar-scripts][text-syntax-data]")
{
    RequireNoGrammarProblems("Batch.arcsyntax");
    RequireNoGrammarProblems("PowerShell.arcsyntax");
    RequireNoGrammarProblems("Shell.arcsyntax");
    RequireScopeTest("syntax_test_batch.bat");
    RequireScopeTest("syntax_test_powershell.ps1");
    RequireScopeTest("syntax_test_shell.sh");
    auto& reg = ShippedGrammars().registry;
    REQUIRE(reg.Find("Batch") != nullptr);
    CHECK(reg.Find("Batch")->LineLocal());
    CHECK(reg.Detect("setup.bat", "", {})->Name() == "Batch");
    CHECK(reg.Detect("GenerateProjects.cmd", "", {})->Name() == "Batch");
    CHECK(reg.Detect("golden-gate.ps1", "", {})->Name() == "PowerShell");
    CHECK(reg.Detect("verify.sh", "", {})->Name() == "Shell");
    CHECK(reg.Detect("home/.bashrc", "", {})->Name() == "Shell");
    CHECK(reg.Detect("run", "#!/bin/bash", {})->Name() == "Shell");
}

TEST_CASE("Grammar Markdown: loads clean, passes its scope test (with embedded JSON and Lua), resolves every embed", "[text-grammar-markdown][text-syntax-data]")
{
    RequireNoGrammarProblems("Markdown.arcsyntax");
    RequireScopeTest("syntax_test_markdown.md");
    auto& reg = ShippedGrammars().registry;
    CHECK(reg.Detect("README.md", "", {})->Name() == "Markdown");
    const auto md = reg.Find("Markdown");
    REQUIRE(md != nullptr);
    for (std::size_t i = 0; i < md->Embeds().size(); ++i)
    {
        INFO(md->Rules().EmbedNames()[i]);
        CHECK(md->Embeds()[i] != nullptr);   // every fence language is a shipped grammar
    }
    CHECK(md->Rules().Desc().notice.find("lite-xl") != std::string::npos);
}

TEST_CASE("Shipped grammars: every v1 language loads with no Problems rows", "[text-syntax-data]")
{
    // The shipped list (spec s4.7): TE3's thirteen, TE7's C (TE7-16) and C++ (TE7-17), then the rest of the
    // languages the engine repo itself uses (Python, ...).
    const std::vector<std::string> shipped{ "Arcane Log", "Batch", "C", "C++", "CSS", "Git Attributes",
                                            "Git Ignore", "HLSL", "HTML", "INI", "JSON", "JavaScript", "Lua",
                                            "Markdown", "Plain Text", "PowerShell", "Python", "Rust", "Shell",
                                            "Svelte", "TOML", "TypeScript", "XML", "YAML" };
    auto& set = ShippedGrammars();
    CHECK(set.registry.Names() == shipped);
    CHECK(set.registry.Names().size() == shipped.size());
    for (const auto& [key, rows] : set.problems)
        for (const auto& row : rows)
        {
            INFO(key + " " + row.rulePath + ": " + row.message);
            CHECK(false);
        }
}

TEST_CASE("Shipped grammars: wordChars is a plain ASCII class body; its extra ASCII is what vim's iskeyword adds", "[text-syntax-data]")
{
    // Plan rev 2 D-R12 / finding 4.2. Every consumer embeds or parses wordChars as a regex character-class BODY:
    // TE3-8 compiles "[" + wordChars + "]"; TE4-4's whole-word search compiles "(?:[" + wordChars + "]|[\p{L}\p{N}])"
    // (rev-2 4.2 / S4: valid whenever "[" + wordChars + "]" is, a leading or trailing '-' included);
    // TE4 (WordChars) and TE5 (VimCharClass) parse it into an ASCII bitset; the vim oracle (TE5a-7, O-4) sets
    // iskeyword=@,48-57,_,192-255 plus the grammar's extra ASCII word characters. So a shipped wordChars is
    // printable ASCII with no escape, no nested class and no negation; a '-' is either a range between two
    // alphanumerics or the last character (a literal); it covers A-Za-z0-9_; and its extra ASCII -- the
    // characters beyond letters, digits and '_' -- is exactly the iskeyword addition below.
    const std::map<std::string, std::string> extraAscii{
        { "Arcane Log", "" }, { "Batch", "" }, { "C", "" }, { "C++", "" }, { "CSS", "-" },
        { "Git Attributes", "-." }, { "Git Ignore", "-." }, { "HLSL", "" }, { "HTML", "-" },
        { "INI", "-." },   // INI: iskeyword+=45,46
        { "JSON", "" }, { "JavaScript", "$" }, { "Lua", "" }, { "Markdown", "" }, { "Plain Text", "" },
        { "PowerShell", "-" }, { "Python", "" }, { "Rust", "" }, { "Shell", "" }, { "Svelte", "$" },
        { "TOML", "-" }, { "TypeScript", "$" }, { "XML", "-.:" }, { "YAML", "-" } };
    auto& reg = ShippedGrammars().registry;
    for (const std::string& name : reg.Names())
    {
        INFO(name);
        REQUIRE(extraAscii.contains(name));
        const std::string& w = reg.Find(name)->Rules().Desc().wordChars;
        REQUIRE_FALSE(w.empty());
        CHECK(w.front() != '^');
        std::bitset<128> ascii;
        for (std::size_t i = 0; i < w.size(); ++i)
        {
            const auto c = static_cast<unsigned char>(w[i]);
            REQUIRE(c >= 0x20u);
            REQUIRE(c < 0x7Fu);
            CHECK(c != '\\');
            CHECK(c != '[');
            CHECK(c != ']');
            if (c == '-' && i > 0 && i + 1 < w.size())   // a range: both ends alphanumeric, in order
            {
                const auto lo = static_cast<unsigned char>(w[i - 1]);
                const auto hi = static_cast<unsigned char>(w[i + 1]);
                REQUIRE(std::isalnum(lo));
                REQUIRE(std::isalnum(hi));
                REQUIRE(lo <= hi);
                for (unsigned v = lo; v <= hi; ++v) ascii.set(v);
                ++i;
                continue;
            }
            ascii.set(c);
        }
        for (unsigned v = 0; v < 128; ++v)
            if (std::isalnum(static_cast<int>(v)) || v == '_') CHECK(ascii.test(v));   // the @,48-57,_ base
        std::string extra;
        for (unsigned v = 0; v < 128; ++v)
            if (ascii.test(v) && !std::isalnum(static_cast<int>(v)) && v != '_') extra += static_cast<char>(v);
        CHECK(extra == extraAscii.at(name));
        // Both embeddings compile: TE3-8's class and TE4-4's TextSearch::WordClass form (rev-2 S4).
        CHECK(Arcane::Text::Regex::Compile("[" + w + "]").has_value());
        CHECK(Arcane::Text::Regex::Compile("(?:[" + w + "]|[\\p{L}\\p{N}])").has_value());
    }
}

TEST_CASE("Grammar C: loads clean, passes its scope test, claims .c", "[text-grammar-c][text-syntax-data]")
{
    RequireNoGrammarProblems("C.arcsyntax");
    RequireScopeTest("syntax_test_c.c");
    auto& reg = ShippedGrammars().registry;
    CHECK(reg.Detect("main.c", "", {})->Name() == "C");
    CHECK(reg.Detect("MAIN.C", "", {})->Name() == "C");   // extension matching is case-insensitive
}

TEST_CASE("Grammar C++: loads clean, passes its scope test, claims the headers (.h is C++)", "[text-grammar-cpp][text-syntax-data]")
{
    RequireNoGrammarProblems("CPP.arcsyntax");
    RequireScopeTest("syntax_test_cpp.cpp");
    auto& reg = ShippedGrammars().registry;
    for (const char* f : { "Game.cpp", "Game.h", "Game.hpp", "Game.inl", "Kernel.cu" })
    {
        INFO(f);
        CHECK(reg.Detect(f, "", {})->Name() == "C++");
    }
    CHECK(reg.Detect("main.c", "", {})->Name() == "C");
}

TEST_CASE("Shipped grammars: no file name or extension is claimed by two grammars", "[text-syntax-data]")
{
    // Detect takes the first claimant in search order, so a second claim would be dead -- or would silently win
    // when the files are renamed. Every `files` entry belongs to exactly one shipped grammar.
    auto& reg = ShippedGrammars().registry;
    std::map<std::string, std::string> owner;
    for (const std::string& name : reg.Names())
        for (const std::string& f : reg.Find(name)->Rules().Desc().files)
        {
            const auto [it, fresh] = owner.emplace(f, name);
            INFO(name << " claims " << f << (fresh ? std::string() : ", already claimed by " + it->second));
            CHECK(fresh);
        }
}

TEST_CASE("Grammar Python: loads clean, passes its scope test, claims .py and python shebangs, carries the lite-xl notice", "[text-grammar-python][text-syntax-data]")
{
    RequireNoGrammarProblems("Python.arcsyntax");
    RequireScopeTest("syntax_test_python.py");
    auto& reg = ShippedGrammars().registry;
    for (const char* f : { "tool.py", "gui.pyw", "stubs.pyi", "script.rpy", "scripts/BUILD.PY" })
    {
        INFO(f);
        CHECK(reg.Detect(f, "", {})->Name() == "Python");
    }
    CHECK(reg.Detect("tool", "#!/usr/bin/env python3", {})->Name() == "Python");
    CHECK(reg.Detect("tool", "#!/usr/bin/python", {})->Name() == "Python");
    CHECK(reg.Detect("tool", "#!/bin/sh", {})->Name() == "Shell");
    REQUIRE(reg.Find("Python") != nullptr);
    CHECK(reg.Find("Python")->Rules().Desc().notice.find("lite-xl data/plugins/language_python.lua (MIT License") != std::string::npos);
}

TEST_CASE("Grammar JavaScript: loads clean, passes its scope test, claims the module flavours and node shebangs, carries the lite-xl notice", "[text-grammar-javascript][text-syntax-data]")
{
    RequireNoGrammarProblems("JavaScript.arcsyntax");
    RequireScopeTest("syntax_test_javascript.js");
    auto& reg = ShippedGrammars().registry;
    for (const char* f : { "app.js", "esm.mjs", "common.cjs", "View.jsx" })
    {
        INFO(f);
        CHECK(reg.Detect(f, "", {})->Name() == "JavaScript");
    }
    CHECK(reg.Detect("package.json", "", {})->Name() == "JSON");   // lite-xl's JavaScript claims .json; JSON keeps it here
    CHECK(reg.Detect("release", "#!/usr/bin/env node", {})->Name() == "JavaScript");
    CHECK(reg.Detect("release", "#!/usr/local/bin/node --harmony", {})->Name() == "JavaScript");
    REQUIRE(reg.Find("JavaScript") != nullptr);
    CHECK(reg.Find("JavaScript")->Rules().Desc().notice.find("lite-xl data/plugins/language_js.lua (MIT License") != std::string::npos);
}

TEST_CASE("Grammar CSS: loads clean, passes its scope test, claims .css, carries the lite-xl notice", "[text-grammar-css][text-syntax-data]")
{
    RequireNoGrammarProblems("CSS.arcsyntax");
    RequireScopeTest("syntax_test_css.css");
    auto& reg = ShippedGrammars().registry;
    CHECK(reg.Detect("app.css", "", {})->Name() == "CSS");
    CHECK(reg.Detect("Theme.CSS", "", {})->Name() == "CSS");
    REQUIRE(reg.Find("CSS") != nullptr);
    CHECK(reg.Find("CSS")->Rules().Desc().notice.find("lite-xl data/plugins/language_css.lua (MIT License") != std::string::npos);
}

TEST_CASE("Grammar HTML: loads clean, passes its scope test (with embedded JavaScript and CSS), claims .html, carries the lite-xl notice", "[text-grammar-html][text-syntax-data]")
{
    RequireNoGrammarProblems("HTML.arcsyntax");
    RequireScopeTest("syntax_test_html.html");
    auto& reg = ShippedGrammars().registry;
    CHECK(reg.Detect("index.html", "", {})->Name() == "HTML");
    CHECK(reg.Detect("legacy.HTM", "", {})->Name() == "HTML");
    CHECK(reg.Detect("icon.svg", "", {})->Name() == "XML");
    const auto html = reg.Find("HTML");
    REQUIRE(html != nullptr);
    CHECK(html->Rules().EmbedNames() == std::vector<std::string>{ "JavaScript", "CSS" });
    for (std::size_t i = 0; i < html->Embeds().size(); ++i)
    {
        INFO(html->Rules().EmbedNames()[i]);
        CHECK(html->Embeds()[i] != nullptr);   // <script> and <style> bodies resolve to shipped grammars
    }
    CHECK(html->Rules().Desc().notice.find("lite-xl data/plugins/language_html.lua (MIT License") != std::string::npos);
}

TEST_CASE("Grammar TypeScript: loads clean, passes its scope test, claims .ts/.mts/.cts/.tsx, credits lite-xl for its JavaScript rules", "[text-grammar-typescript][text-syntax-data]")
{
    RequireNoGrammarProblems("TypeScript.arcsyntax");
    RequireScopeTest("syntax_test_typescript.ts");
    auto& reg = ShippedGrammars().registry;
    for (const char* f : { "release.ts", "esm.mts", "common.cts", "App.tsx", "types.d.ts" })
    {
        INFO(f);
        CHECK(reg.Detect(f, "", {})->Name() == "TypeScript");
    }
    CHECK(reg.Detect("app.js", "", {})->Name() == "JavaScript");
    REQUIRE(reg.Find("TypeScript") != nullptr);
    CHECK(reg.Find("TypeScript")->Rules().Desc().notice.find("lite-xl data/plugins/language_js.lua (MIT License") != std::string::npos);
}

TEST_CASE("Grammar Rust: loads clean, passes its scope test, claims .rs", "[text-grammar-rust][text-syntax-data]")
{
    RequireNoGrammarProblems("Rust.arcsyntax");
    RequireScopeTest("syntax_test_rust.rs");
    auto& reg = ShippedGrammars().registry;
    CHECK(reg.Detect("ArcaneHub/src/main.rs", "", {})->Name() == "Rust");
    CHECK(reg.Detect("Cargo.toml", "", {})->Name() == "TOML");
    REQUIRE(reg.Find("Rust") != nullptr);
    CHECK(reg.Find("Rust")->Rules().Desc().notice.empty());   // original work, nothing ported

    // Block comments nest (to COMMENT_DEPTH levels): the first */ closes only the inner comment.
    Arcane::Text::StateTable states;
    Arcane::Text::MatchScratch scratch{ Arcane::Text::RegexLimits{} };
    Arcane::Text::Tokenizer t(*reg.Find("Rust"), states, scratch);
    const Arcane::Text::LineTokens open = t.TokenizeLine("/* a /* b /* c */ */", Arcane::Text::StateTable::kRoot);
    CHECK(open.endState != Arcane::Text::StateTable::kRoot);   // one level is still open
    const Arcane::Text::LineTokens close = t.TokenizeLine("*/ fn", open.endState);
    CHECK(close.endState == Arcane::Text::StateTable::kRoot);
}

TEST_CASE("Grammar Svelte: loads clean, passes its scope test (script as TypeScript or JavaScript, style as CSS, {expressions} as TypeScript), claims .svelte", "[text-grammar-svelte][text-syntax-data]")
{
    RequireNoGrammarProblems("Svelte.arcsyntax");
    RequireScopeTest("syntax_test_svelte.svelte");
    auto& reg = ShippedGrammars().registry;
    CHECK(reg.Detect("ArcaneHub/src/lib/components/Button.svelte", "", {})->Name() == "Svelte");
    const auto svelte = reg.Find("Svelte");
    REQUIRE(svelte != nullptr);
    CHECK(svelte->Rules().Desc().notice.empty());   // original work, nothing ported
    for (std::size_t i = 0; i < svelte->Embeds().size(); ++i)
    {
        INFO(svelte->Rules().EmbedNames()[i]);
        CHECK(svelte->Embeds()[i] != nullptr);   // TypeScript, JavaScript and CSS all resolve
    }
    CHECK(svelte->Rules().EmbedNames().size() == 3u);
}

TEST_CASE("Grammar Git Ignore and Git Attributes: load clean, pass their scope tests, claim .gitignore and .gitattributes by whole name", "[text-grammar-git][text-syntax-data]")
{
    RequireNoGrammarProblems("GitIgnore.arcsyntax");
    RequireNoGrammarProblems("GitAttributes.arcsyntax");
    RequireScopeTest("syntax_test_gitignore.gitignore");
    RequireScopeTest("syntax_test_gitattributes.gitattributes");
    auto& reg = ShippedGrammars().registry;
    CHECK(reg.Detect(".gitignore", "", {})->Name() == "Git Ignore");
    CHECK(reg.Detect("ArcaneHub/.gitignore", "", {})->Name() == "Git Ignore");
    CHECK(reg.Detect(".gitattributes", "", {})->Name() == "Git Attributes");
    CHECK(reg.Detect("ThirdParty/Catch2/.gitattributes", "", {})->Name() == "Git Attributes");
    CHECK(reg.Detect(".gitconfig", "", {})->Name() == "INI");   // unchanged
    for (const char* name : { "Git Ignore", "Git Attributes" })
    {
        INFO(name);
        REQUIRE(reg.Find(name) != nullptr);
        CHECK(reg.Find(name)->Rules().Desc().notice.empty());   // original work, nothing ported
        CHECK(reg.Find(name)->Rules().Desc().lineLocal);
    }
}

TEST_CASE("Small claims: .gltf is JSON, Cargo.lock is TOML (whole name; other .lock files stay plain)", "[text-grammar-json][text-grammar-toml][text-syntax-data]")
{
    auto& reg = ShippedGrammars().registry;
    CHECK(reg.Detect("Tests/ArcaneTests/data/gltf/nested.gltf", "", {})->Name() == "JSON");
    CHECK(reg.Detect("Scene.GLTF", "", {})->Name() == "JSON");
    CHECK(reg.Detect("ArcaneHub/src-tauri/Cargo.lock", "", {})->Name() == "TOML");
    CHECK(reg.Detect("package-lock.json", "", {})->Name() == "JSON");
    CHECK(reg.Detect("pnpm.lock", "", {})->Name() == "Plain Text");
}
