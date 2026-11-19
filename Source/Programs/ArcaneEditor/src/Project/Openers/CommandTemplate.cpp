#include "Project/Openers/CommandTemplate.hpp"

#include "Project/RuntimeLaunch.hpp"   // QuoteArg -- the one Win32 argv escaper

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>   // MultiByteToWideChar / WideCharToMultiByte
#endif

namespace Arcane::Editor::Openers
{
    namespace
    {
        std::wstring Native(const std::filesystem::path& p)
        {
            std::filesystem::path copy = p;
            copy.make_preferred();
            return copy.wstring();
        }
    }

    std::wstring Utf8ToWide(std::string_view utf8)
    {
#ifdef _WIN32
        if (utf8.empty())
            return {};
        const int n = ::MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), nullptr, 0);
        if (n <= 0)
            return {};
        std::wstring out(static_cast<std::size_t>(n), L'\0');
        ::MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), out.data(), n);
        return out;
#else
        return std::filesystem::path(std::u8string(utf8.begin(), utf8.end())).wstring();
#endif
    }

    std::string WideToUtf8(std::wstring_view wide)
    {
#ifdef _WIN32
        if (wide.empty())
            return {};
        const int n = ::WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), nullptr, 0, nullptr, nullptr);
        if (n <= 0)
            return {};
        std::string out(static_cast<std::size_t>(n), '\0');
        ::WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), out.data(), n, nullptr, nullptr);
        return out;
#else
        const std::u8string u8 = std::filesystem::path(std::wstring(wide)).u8string();
        return std::string(u8.begin(), u8.end());
#endif
    }

    std::string PathUtf8(const std::filesystem::path& path)
    {
        return WideToUtf8(path.wstring());
    }

    std::vector<std::wstring> SplitCommandLine(std::wstring_view s)
    {
        std::vector<std::wstring> out;
        std::wstring cur;
        bool inArg = false;      // a token has started (a bare "" is an empty argument)
        bool inQuotes = false;
        std::size_t i = 0;
        while (i < s.size())
        {
            const wchar_t c = s[i];
            if ((c == L' ' || c == L'\t') && !inQuotes)
            {
                if (inArg)
                {
                    out.push_back(std::move(cur));
                    cur.clear();
                    inArg = false;
                }
                ++i;
                continue;
            }
            inArg = true;
            if (c == L'\\')
            {
                std::size_t n = 0;
                while (i < s.size() && s[i] == L'\\')
                {
                    ++n;
                    ++i;
                }
                if (i < s.size() && s[i] == L'"')
                {
                    cur.append(n / 2, L'\\');
                    if (n % 2 == 1)
                    {
                        cur.push_back(L'"');   // an escaped quote; the next turn sees what follows it
                        ++i;
                    }
                    // even: the quote is a delimiter, handled by the next turn
                }
                else
                    cur.append(n, L'\\');
                continue;
            }
            if (c == L'"')
            {
                ++i;
                if (inQuotes && i < s.size() && s[i] == L'"')
                {
                    cur.push_back(L'"');   // "" inside quotes: a literal quote, and the quoted run ends
                    ++i;
                    inQuotes = false;
                    continue;
                }
                inQuotes = !inQuotes;
                continue;
            }
            cur.push_back(c);
            ++i;
        }
        if (inArg)
            out.push_back(std::move(cur));
        return out;
    }

    ExpandedArgs ExpandTemplate(std::string_view argsTemplate, const TemplateContext& c)
    {
        ExpandedArgs out;
        for (const std::wstring& token : SplitCommandLine(Utf8ToWide(argsTemplate)))
        {
            std::wstring arg;
            for (std::size_t i = 0; i < token.size(); ++i)
            {
                const wchar_t ch = token[i];
                const bool doubled = i + 1 < token.size() && token[i + 1] == ch;
                if ((ch == L'{' || ch == L'}') && doubled)
                {
                    arg.push_back(ch);
                    ++i;
                    continue;
                }
                if (ch == L'}')
                {
                    out.error = "unmatched '}' in the arguments (write }} for a literal brace)";
                    return out;
                }
                if (ch != L'{')
                {
                    arg.push_back(ch);
                    continue;
                }
                const std::size_t close = token.find(L'}', i + 1);
                if (close == std::wstring::npos)
                {
                    out.error = "unclosed '{' in the arguments (write {{ for a literal brace)";
                    return out;
                }
                const std::wstring name = token.substr(i + 1, close - i - 1);
                if (name == L"file")
                    arg += Native(c.file);
                else if (name == L"line")
                    arg += std::to_wstring(c.line);
                else if (name == L"col")
                    arg += std::to_wstring(c.column);
                else if (name == L"project")
                {
                    if (c.project.empty())
                    {
                        out.error = "{project} is used but no project is open";
                        return out;
                    }
                    arg += Native(c.project);
                }
                else if (name == L"solution")
                {
                    if (c.solution.empty())
                    {
                        out.error = "{solution} is used but the project has no solution (.slnx) yet";
                        return out;
                    }
                    arg += Native(c.solution);
                }
                else
                {
                    out.error = "unknown placeholder {" + WideToUtf8(name) +
                                "} (use {file}, {line}, {col}, {project} or {solution})";
                    return out;
                }
                i = close;
            }
            out.argv.push_back(std::move(arg));
        }
        return out;
    }

    std::wstring BuildCommandLine(const std::filesystem::path& program, std::span<const std::wstring> argv)
    {
        std::wstring cmd = RuntimeLaunch::QuoteArg(Native(program));
        for (const std::wstring& a : argv)
        {
            cmd.push_back(L' ');
            cmd += RuntimeLaunch::QuoteArg(a);
        }
        return cmd;
    }

    std::string PreviewCommandLine(const CustomEditor& editor, const TemplateContext& context)
    {
        const ExpandedArgs args = ExpandTemplate(EffectiveArgs(editor), context);
        if (!args.Ok())
            return "error: " + args.error;
        return WideToUtf8(BuildCommandLine(std::filesystem::path(Utf8ToWide(editor.exe)), args.argv));
    }
}
