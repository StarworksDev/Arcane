#pragma once

// A custom program's argument template (text editor spec s5.6) -> argv ->
// one Windows command line. The template is split by CommandLineToArgvW's
// own rules (what the user quoted stays one argument), placeholders expand
// INSIDE each argument (so a {file} with spaces never splits, quoted or not),
// and every argument is re-quoted with RuntimeLaunch::QuoteArg -- a
// {project} ending in a backslash or a value holding a quote reaches the
// program as exactly one argument. Placeholders: {file} {line} {col}
// {project} {solution}; {{ and }} are literal braces. Pure;
// CommandTemplateTest round-trips it through the real CommandLineToArgvW.

#include "Project/Openers/CustomEditors.hpp"

#include <cstdint>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace Arcane::Editor::Openers
{
    struct TemplateContext
    {
        std::filesystem::path file;
        std::uint32_t line = 1;           // 1-based
        std::uint32_t column = 1;         // 1-based, in characters
        std::filesystem::path project;    // the project root; empty = no project open
        std::filesystem::path solution;   // the project's .slnx; empty = none generated yet
    };

    struct ExpandedArgs
    {
        std::vector<std::wstring> argv;   // the arguments, without the program
        std::string error;                // empty = expanded
        [[nodiscard]] bool Ok() const noexcept { return error.empty(); }
    };

    // CommandLineToArgvW's rules for the arguments after argv[0]: space and tab
    // separate outside quotes; 2n backslashes before a quote give n and the
    // quote toggles; 2n+1 give n and a literal quote; other backslashes are
    // literal; inside quotes, "" is a literal quote that ends the quoted run.
    [[nodiscard]] std::vector<std::wstring> SplitCommandLine(std::wstring_view args);
    [[nodiscard]] ExpandedArgs ExpandTemplate(std::string_view argsTemplate, const TemplateContext& context);
    // QuoteArg(program) + ' ' + QuoteArg(each argument).
    [[nodiscard]] std::wstring BuildCommandLine(const std::filesystem::path& program, std::span<const std::wstring> argv);
    // The command line `editor` would run for `context` (EffectiveArgs), as
    // UTF-8 -- the Open With page's live preview; "error: <why>" when it does not expand.
    [[nodiscard]] std::string PreviewCommandLine(const CustomEditor& editor, const TemplateContext& context);

    [[nodiscard]] std::wstring Utf8ToWide(std::string_view utf8);
    [[nodiscard]] std::string WideToUtf8(std::wstring_view wide);
    [[nodiscard]] std::string PathUtf8(const std::filesystem::path& path);   // never throws on a non-ASCII path
}
