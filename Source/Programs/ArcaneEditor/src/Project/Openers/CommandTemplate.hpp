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
        std::filesystem::path file;       // empty = no file: {file} is then an error
        std::uint32_t line = 1;           // 1-based; 0 expands as 1
        std::uint32_t column = 1;         // 1-based, in characters; 0 expands as 1
        std::filesystem::path project;    // the project root; empty = no project open
        std::filesystem::path solution;   // the project's .slnx; empty = none generated yet
    };

    struct ExpandedArgs
    {
        std::vector<std::wstring> argv;   // the arguments, without the program; empty on error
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

    // None of these throws (R3-14). Invalid UTF-8 bytes, unpaired surrogates
    // and values above U+10FFFF become U+FFFD; no std::filesystem conversion
    // is involved (on POSIX a file name may hold any bytes).
    [[nodiscard]] std::wstring Utf8ToWide(std::string_view utf8);
    [[nodiscard]] std::string WideToUtf8(std::wstring_view wide);
    [[nodiscard]] std::string PathUtf8(const std::filesystem::path& path);
    // A path from UTF-8 with no std::filesystem string conversion on POSIX
    // (the bytes are taken as given); never throws.
    [[nodiscard]] std::filesystem::path PathFromUtf8(std::string_view utf8);

    namespace Detail
    {
        // The POSIX halves of Utf8ToWide / WideToUtf8 (wchar_t is UTF-32
        // there). Compiled on every platform so the Windows desk tests them
        // too. One U+FFFD per invalid byte (Text::Utf8::DecodeAt's units);
        // a surrogate or a value above U+10FFFF encodes as U+FFFD.
        [[nodiscard]] std::u32string Utf8ToUtf32Lossy(std::string_view utf8);
        [[nodiscard]] std::string Utf32ToUtf8Lossy(std::u32string_view utf32);
    }
}
