// TE7-4: argument templates -> argv -> one Windows command line (text editor
// spec s5.6). SplitCommandLine and the round trip are checked against the
// real CommandLineToArgvW, the authority.
#include <catch2/catch_test_macros.hpp>
#include <rapidcheck.h>
#include <rapidcheck/catch.h>

#include "Project/Openers/CommandTemplate.hpp"

#include <memory>
#include <string>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shellapi.h>   // CommandLineToArgvW (shell32.lib: OsShell.cpp's #pragma links it)
#endif

using namespace Arcane::Editor::Openers;
using V = std::vector<std::wstring>;

TEST_CASE("SplitCommandLine: CommandLineToArgvW's rules for the arguments", "[text-openers]")
{
    CHECK(SplitCommandLine(L"") == V{});
    CHECK(SplitCommandLine(L"  a\tb  ") == V{ L"a", L"b" });
    CHECK(SplitCommandLine(LR"(-g "{file}:{line}:{col}")") == V{ L"-g", L"{file}:{line}:{col}" });
    CHECK(SplitCommandLine(LR"("" x)") == V{ L"", L"x" });
    CHECK(SplitCommandLine(LR"(a\\b c\"d)") == V{ LR"(a\\b)", LR"(c"d)" });
    CHECK(SplitCommandLine(LR"("a\\" b)") == V{ LR"(a\)", L"b" });
    CHECK(SplitCommandLine(LR"("a""b c")") == V{ LR"(a"b)", L"c" });   // "" inside quotes: a literal quote that ends the quoted run
    CHECK(SplitCommandLine(LR"(""")") == V{ LR"(")" });
}

TEST_CASE("ExpandTemplate: placeholders expand inside arguments; quoting is per argument", "[text-openers]")
{
    TemplateContext c;
    c.file = L"D:\\My Game\\Source\\Game Mode.cpp";
    c.line = 42;
    c.column = 7;
    c.project = L"D:\\My Game\\";
    c.solution = L"D:\\My Game\\MyGame.slnx";
    CHECK(ExpandTemplate(R"(-g "{file}:{line}:{col}")", c).argv == V{ L"-g", L"D:\\My Game\\Source\\Game Mode.cpp:42:7" });
    CHECK(ExpandTemplate(R"("{file}:{line}:{col}")", c).argv == V{ L"D:\\My Game\\Source\\Game Mode.cpp:42:7" });
    CHECK(ExpandTemplate(R"(-n{line} -c{col} "{file}")", c).argv == V{ L"-n42", L"-c7", L"D:\\My Game\\Source\\Game Mode.cpp" });
    CHECK(ExpandTemplate(R"(--line {line} --column {col} "{file}")", c).argv
          == V{ L"--line", L"42", L"--column", L"7", L"D:\\My Game\\Source\\Game Mode.cpp" });
    CHECK(ExpandTemplate(R"(nvim +{line} "{file}")", c).argv == V{ L"nvim", L"+42", L"D:\\My Game\\Source\\Game Mode.cpp" });
    CHECK(ExpandTemplate(R"(--root "{project}" --sln {solution} {{literal}})", c).argv
          == V{ L"--root", L"D:\\My Game\\", L"--sln", L"D:\\My Game\\MyGame.slnx", L"{literal}" });
}

TEST_CASE("ExpandTemplate: errors name the problem", "[text-openers]")
{
    TemplateContext c;
    c.file = L"D:\\p\\a.cpp";
    CHECK(ExpandTemplate("{file", c).error == "unclosed '{' in the arguments (write {{ for a literal brace)");
    CHECK(ExpandTemplate("x}", c).error == "unmatched '}' in the arguments (write }} for a literal brace)");
    CHECK(ExpandTemplate("{path}", c).error == "unknown placeholder {path} (use {file}, {line}, {col}, {project} or {solution})");
    CHECK(ExpandTemplate("{project}", c).error == "{project} is used but no project is open");
    CHECK(ExpandTemplate("{solution}", c).error == "{solution} is used but the project has no solution (.slnx) yet");
    CHECK(ExpandTemplate("\"{file}\"", c).Ok());
}

TEST_CASE("PreviewCommandLine: the exact command line, or the template error", "[text-openers]")
{
    TemplateContext c;
    c.file = L"D:\\p\\a b.cpp";
    c.line = 3;
    c.column = 9;
    const CustomEditor vscode{ "vscode", "Visual Studio Code",
                               "C:\\Users\\me\\AppData\\Local\\Programs\\Microsoft VS Code\\Code.exe",
                               R"(-g "{file}:{line}:{col}")" };
    CHECK(PreviewCommandLine(vscode, c)
          == R"("C:\Users\me\AppData\Local\Programs\Microsoft VS Code\Code.exe" -g "D:\p\a b.cpp:3:9")");
    CHECK(PreviewCommandLine(CustomEditor{ "ed", "Ed", "ed.exe", "" }, c) == R"(ed.exe "D:\p\a b.cpp")");
    CHECK(PreviewCommandLine(CustomEditor{ "bad", "Bad", "x.exe", "{nope}" }, c)
          == "error: unknown placeholder {nope} (use {file}, {line}, {col}, {project} or {solution})");
}

TEST_CASE("Utf8ToWide / WideToUtf8 round-trip non-ASCII paths", "[text-openers]")
{
    const std::string utf8 = "D:\\caf\xC3\xA9\\\xE6\x97\xA5\xE6\x9C\xAC.lua";
    CHECK(WideToUtf8(Utf8ToWide(utf8)) == utf8);
    CHECK(Utf8ToWide(utf8) == L"D:\\caf\u00E9\\\u65E5\u672C.lua");
}

#ifdef _WIN32
namespace
{
    struct LocalFreeDeleter { void operator()(LPWSTR* p) const { ::LocalFree(p); } };

    V Reference(const std::wstring& commandLine, bool dropProgram)
    {
        int argc = 0;
        std::unique_ptr<LPWSTR, LocalFreeDeleter> argv(::CommandLineToArgvW(commandLine.c_str(), &argc));
        V out;
        for (int i = dropProgram ? 1 : 0; i < argc; ++i)
            out.emplace_back(argv.get()[i]);
        return out;
    }
}

TEST_CASE("SplitCommandLine agrees with CommandLineToArgvW on generated argument strings", "[text-openers]")
{
    rc::prop("same argv", [] {
        const std::string pick = *rc::gen::container<std::string>(rc::gen::element('a', ' ', '\t', '"', '\\', 'b'));
        const std::wstring args(pick.begin(), pick.end());
        RC_ASSERT(SplitCommandLine(args) == Reference(L"x.exe " + args, true));
    });
}

TEST_CASE("BuildCommandLine round-trips any argv through CommandLineToArgvW", "[text-openers]")
{
    rc::prop("round trip", [] {
        const auto args = *rc::gen::container<std::vector<std::string>>(
            rc::gen::container<std::string>(rc::gen::element('a', ' ', '\t', '"', '\\', 'Z')));
        V argv;
        for (const std::string& a : args)
            argv.emplace_back(a.begin(), a.end());
        const std::wstring program = L"C:\\Program Files\\Tool\\tool.exe";
        const V parsed = Reference(BuildCommandLine(program, argv), false);
        RC_ASSERT(parsed.size() == argv.size() + 1);
        RC_ASSERT(parsed[0] == program);
        for (std::size_t i = 0; i < argv.size(); ++i)
            RC_ASSERT(parsed[i + 1] == argv[i]);
    });
}

TEST_CASE("An expanded template reaches the program as exactly its argv", "[text-openers]")
{
    TemplateContext c;
    c.file = L"D:\\q\"uote\\x.cpp";   // a quote no real path has: the escaping still holds
    c.project = L"D:\\My Game\\";
    c.line = 1;
    c.column = 1;
    const ExpandedArgs a = ExpandTemplate(R"(--root {project} -g "{file}:{line}")", c);
    REQUIRE(a.Ok());
    CHECK(Reference(BuildCommandLine(L"C:\\t.exe", a.argv), true) == a.argv);
}
#endif
