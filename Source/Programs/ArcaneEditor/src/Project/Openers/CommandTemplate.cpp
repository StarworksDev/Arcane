#include "Project/Openers/CommandTemplate.hpp"

#include "Project/RuntimeLaunch.hpp"   // QuoteArg -- the one Win32 argv escaper

#include <Arcane/Text/Core/Utf8.hpp>     // DecodeAt / Append -- the lossy POSIX conversions

#include <algorithm>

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
    namespace Detail
    {
        std::u32string Utf8ToUtf32Lossy(std::string_view utf8)
        {
            std::u32string out;
            out.reserve(utf8.size());
            for (std::size_t i = 0; i < utf8.size();)
            {
                const Arcane::Text::Utf8::Unit u = Arcane::Text::Utf8::DecodeAt(utf8, i);
                out.push_back(u.valid ? u.cp : U'\uFFFD');
                i += std::max<std::size_t>(1, u.length);   // an invalid byte is one unit
            }
            return out;
        }

        std::string Utf32ToUtf8Lossy(std::u32string_view utf32)
        {
            std::string out;
            out.reserve(utf32.size());
            for (const char32_t cp : utf32)
            {
                const bool scalar = cp <= 0x10FFFFu && (cp < 0xD800u || cp > 0xDFFFu);
                Arcane::Text::Utf8::Append(out, scalar ? cp : U'\uFFFD');   // Append would write a surrogate as WTF-8
            }
            return out;
        }
    }

    namespace
    {
        // The path's native string as the wide string a command line holds.
        // Windows: the native wchar_t string itself (no conversion). POSIX:
        // the native bytes through the lossy UTF-8 decode -- path::wstring()
        // would throw filesystem_error on a name that is not UTF-8.
        std::wstring Native(const std::filesystem::path& p)
        {
#ifdef _WIN32
            std::filesystem::path copy = p;
            copy.make_preferred();
            return copy.native();
#else
            return Utf8ToWide(p.native());
#endif
        }

        // A path from UTF-8 with no std::filesystem conversion on POSIX.
        std::filesystem::path PathFromUtf8(std::string_view utf8)
        {
#ifdef _WIN32
            return std::filesystem::path(Utf8ToWide(utf8));
#else
            return std::filesystem::path(std::string(utf8));   // native bytes as given
#endif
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
        const std::u32string u32 = Detail::Utf8ToUtf32Lossy(utf8);
        std::wstring out;
        out.reserve(u32.size());
        for (const char32_t cp : u32)
            out.push_back(static_cast<wchar_t>(cp));   // wchar_t is UTF-32 here
        return out;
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
        std::u32string u32;
        u32.reserve(wide.size());
        for (const wchar_t wc : wide)
            u32.push_back(static_cast<char32_t>(static_cast<std::uint32_t>(wc)));   // a negative wchar_t lands above U+10FFFF -> U+FFFD
        return Detail::Utf32ToUtf8Lossy(u32);
#endif
    }

    std::string PathUtf8(const std::filesystem::path& path)
    {
#ifdef _WIN32
        return WideToUtf8(path.native());   // an unpaired surrogate -> U+FFFD
#else
        return Detail::Utf32ToUtf8Lossy(Detail::Utf8ToUtf32Lossy(path.native()));   // bytes that are not UTF-8 -> U+FFFD
#endif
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
        const auto fail = [&out](std::string why) {
            out.argv.clear();   // an error carries no argv
            out.error = std::move(why);
            return out;
        };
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
                    return fail("unmatched '}' in the arguments (write }} for a literal brace)");
                if (ch != L'{')
                {
                    arg.push_back(ch);
                    continue;
                }
                const std::size_t close = token.find(L'}', i + 1);
                if (close == std::wstring::npos)
                    return fail("unclosed '{' in the arguments (write {{ for a literal brace)");
                const std::wstring name = token.substr(i + 1, close - i - 1);
                if (name == L"file")
                {
                    if (c.file.empty())
                        return fail("{file} is used but there is no file");
                    arg += Native(c.file);
                }
                else if (name == L"line")
                    arg += std::to_wstring(std::max<std::uint32_t>(1, c.line));     // 1-based: 0 reads as 1
                else if (name == L"col")
                    arg += std::to_wstring(std::max<std::uint32_t>(1, c.column));
                else if (name == L"project")
                {
                    if (c.project.empty())
                        return fail("{project} is used but no project is open");
                    arg += Native(c.project);
                }
                else if (name == L"solution")
                {
                    if (c.solution.empty())
                        return fail("{solution} is used but the project has no solution (.slnx) yet");
                    arg += Native(c.solution);
                }
                else
                    return fail("unknown placeholder {" + WideToUtf8(name) +
                                "} (use {file}, {line}, {col}, {project} or {solution})");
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
        return WideToUtf8(BuildCommandLine(PathFromUtf8(editor.exe), args.argv));
    }
}
