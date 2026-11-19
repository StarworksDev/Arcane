#include "Project/Openers/EditorPresets.hpp"

#include "Project/Openers/CommandTemplate.hpp"   // WideToUtf8, PathUtf8
#include "Project/Openers/ProgramLaunch.hpp"     // ProcessPathVariable, ResolveProgram, ProgramFileExists

#include <algorithm>
#include <cwctype>
#include <iterator>
#include <system_error>
#include <utility>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>   // RegOpenKeyExW, RegEnumKeyExW, RegGetValueW, ExpandEnvironmentStringsW
#pragma comment(lib, "advapi32.lib")
#endif

namespace Arcane::Editor::Openers
{
    namespace
    {
        struct PresetRule
        {
            const char* id;
            const char* name;
            const char* args;
            std::vector<std::wstring> appPaths;          // App Paths\<exe>
            std::vector<std::wstring> displayPrefixes;   // uninstall DisplayName starts with (any case)
            std::vector<std::wstring> installExes;       // under InstallLocation, first that exists wins
            std::vector<std::wstring> pathExes;          // bare names on PATH
            std::vector<std::pair<std::wstring, std::wstring>> pathShims;   // a PATH script -> the exe relative to its folder
        };

        const std::vector<PresetRule>& Rules()
        {
            static const std::vector<PresetRule> rules = {
                { "vscode", "Visual Studio Code", "-g \"{file}:{line}:{col}\"",
                  {}, { L"Microsoft Visual Studio Code" }, { L"Code.exe" }, {}, { { L"code.cmd", L"..\\Code.exe" } } },
                { "sublime", "Sublime Text", "\"{file}:{line}:{col}\"",
                  { L"sublime_text.exe" }, { L"Sublime Text" }, { L"subl.exe", L"sublime_text.exe" }, { L"subl.exe" }, {} },
                { "notepadpp", "Notepad++", "-n{line} -c{col} \"{file}\"",
                  { L"notepad++.exe" }, { L"Notepad++" }, { L"notepad++.exe" }, { L"notepad++.exe" }, {} },
                { "rider", "JetBrains Rider", "--line {line} --column {col} \"{file}\"",
                  {}, { L"JetBrains Rider" }, { L"bin\\rider64.exe" }, { L"rider64.exe" }, {} },
                { "clion", "CLion", "--line {line} --column {col} \"{file}\"",
                  {}, { L"CLion" }, { L"bin\\clion64.exe" }, { L"clion64.exe" }, {} },
            };
            return rules;
        }

        std::wstring LowerW(std::wstring_view s)
        {
            std::wstring out(s);
            for (wchar_t& c : out)
                c = static_cast<wchar_t>(std::towlower(static_cast<wint_t>(c)));
            return out;
        }

        bool StartsWithI(std::wstring_view text, std::wstring_view prefix)
        {
            return text.size() >= prefix.size() && LowerW(text.substr(0, prefix.size())) == LowerW(prefix);
        }

        bool SameFileNameI(const std::filesystem::path& a, const std::filesystem::path& b)
        {
            return LowerW(a.filename().wstring()) == LowerW(b.filename().wstring());
        }

        struct Found
        {
            std::filesystem::path exe;
            std::string foundBy;
        };

        // App Paths names one exe; a preset that prefers a sibling (subl.exe
        // beside sublime_text.exe) takes it when it is there.
        std::filesystem::path PreferListed(const InstalledAppProbe& probe, const std::filesystem::path& found,
                                           const std::vector<std::wstring>& installExes)
        {
            for (const std::wstring& rel : installExes)
            {
                const std::filesystem::path candidate = found.parent_path() / std::filesystem::path(rel).filename();
                if (probe.IsFile(candidate))
                    return candidate;
            }
            return found;
        }

        std::optional<Found> FindProgram(const InstalledAppProbe& probe, const std::vector<UninstallEntry>& installs,
                                         const PresetRule& rule)
        {
            for (const std::wstring& name : rule.appPaths)
                if (const auto p = probe.AppPath(name); p && probe.IsFile(*p))
                    return Found{ PreferListed(probe, *p, rule.installExes), "App Paths" };

            for (const UninstallEntry& e : installs)
            {
                const bool named = std::any_of(rule.displayPrefixes.begin(), rule.displayPrefixes.end(),
                                               [&](const std::wstring& pre) { return StartsWithI(e.displayName, pre); });
                if (!named)
                    continue;
                const std::string by = "installed: " + WideToUtf8(e.displayName);
                if (!e.installLocation.empty())
                    for (const std::wstring& rel : rule.installExes)
                        if (const std::filesystem::path p = (std::filesystem::path(e.installLocation) / rel).lexically_normal();
                            probe.IsFile(p))
                            return Found{ p, by };
                if (const std::filesystem::path icon = ExeFromDisplayIcon(e.displayIcon); !icon.empty() && probe.IsFile(icon))
                    for (const std::wstring& rel : rule.installExes)
                        if (SameFileNameI(icon, rel))
                            return Found{ icon, by };
            }

            for (const std::wstring& name : rule.pathExes)
                if (const auto p = probe.OnPath(name); p && probe.IsFile(*p))
                    return Found{ *p, "PATH" };
            for (const auto& [script, rel] : rule.pathShims)
                if (const auto p = probe.OnPath(script))
                    if (const std::filesystem::path exe = (p->parent_path() / rel).lexically_normal(); probe.IsFile(exe))
                        return Found{ exe, "PATH" };
            return std::nullopt;
        }

        std::optional<DetectedEditor> DetectNeovimInTerminal(const InstalledAppProbe& probe,
                                                             const std::vector<UninstallEntry>& installs)
        {
            std::optional<std::filesystem::path> wt = probe.AppPath(L"wt.exe");
            if (!wt || !probe.IsFile(*wt))
                wt = probe.OnPath(L"wt.exe");
            if (!wt || !probe.IsFile(*wt))
                return std::nullopt;

            std::string nvim;
            std::string by = "PATH";
            if (const auto onPath = probe.OnPath(L"nvim.exe"); onPath && probe.IsFile(*onPath))
                nvim = "nvim";
            else
                for (const UninstallEntry& e : installs)
                {
                    if (!StartsWithI(e.displayName, L"Neovim") || e.installLocation.empty())
                        continue;
                    const std::filesystem::path p = (std::filesystem::path(e.installLocation) / L"bin\\nvim.exe").lexically_normal();
                    if (!probe.IsFile(p))
                        continue;
                    nvim = "\"" + EscapeTemplateLiteral(PathUtf8(p)) + "\"";
                    by = "installed: " + WideToUtf8(e.displayName);
                    break;
                }
            if (nvim.empty())
                return std::nullopt;
            return DetectedEditor{ CustomEditor{ "nvim-wt", "Neovim (Windows Terminal)", PathUtf8(*wt),
                                                 nvim + " +{line} \"{file}\"" }, by };
        }
    }

    std::vector<DetectedEditor> DetectInstalledEditors(const InstalledAppProbe& probe)
    {
        const std::vector<UninstallEntry> installs = probe.UninstallEntries();
        std::vector<DetectedEditor> out;
        for (const PresetRule& rule : Rules())
            if (const std::optional<Found> f = FindProgram(probe, installs, rule))
                out.push_back(DetectedEditor{ CustomEditor{ rule.id, rule.name, PathUtf8(f->exe), rule.args }, f->foundBy });
        if (std::optional<DetectedEditor> nvim = DetectNeovimInTerminal(probe, installs))
            out.push_back(std::move(*nvim));
        return out;
    }

    std::vector<std::string_view> DetectablePresetIds()
    {
        std::vector<std::string_view> out;
        for (const PresetRule& rule : Rules())
            out.emplace_back(rule.id);
        out.emplace_back("nvim-wt");   // DetectNeovimInTerminal's
        return out;
    }

    std::filesystem::path ExeFromDisplayIcon(std::wstring_view icon)
    {
        std::wstring s(icon);
        const auto trim = [](std::wstring& t) {
            while (!t.empty() && std::iswspace(static_cast<wint_t>(t.front()))) t.erase(t.begin());
            while (!t.empty() && std::iswspace(static_cast<wint_t>(t.back()))) t.pop_back();
        };
        trim(s);
        if (!s.empty() && s.front() == L'"')
        {
            const std::size_t close = s.find(L'"', 1);
            if (close == std::wstring::npos)
                return {};
            s = s.substr(1, close - 1);
        }
        else if (const std::size_t comma = s.rfind(L','); comma != std::wstring::npos)
            s = s.substr(0, comma);   // ",0" is the icon index
        trim(s);
        const std::filesystem::path p(s);
        return LowerW(p.extension().wstring()) == L".exe" ? p : std::filesystem::path{};
    }

    std::string EscapeTemplateLiteral(std::string_view text)
    {
        std::string out;
        out.reserve(text.size());
        for (const char c : text)
        {
            out.push_back(c);
            if (c == '{' || c == '}')
                out.push_back(c);
        }
        return out;
    }

    std::optional<std::filesystem::path> WindowsInstalledAppProbe::OnPath(std::wstring_view exeName) const
    {
        // TE7-5's walk: <dir>\<name> as given (these names carry their .exe / .cmd),
        // existence by GetFileAttributesW -- an execution alias is found (7.1).
        const std::filesystem::path p = ResolveProgram(WideToUtf8(exeName), ProcessPathVariable());
        if (p.empty())
            return std::nullopt;
        return p;
    }

    bool WindowsInstalledAppProbe::IsFile(const std::filesystem::path& path) const
    {
        return ProgramFileExists(path);   // not is_regular_file: it says no to WindowsApps\wt.exe
    }

#ifdef _WIN32
    namespace
    {
        constexpr wchar_t kAppPaths[]  = L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\App Paths\\";
        constexpr wchar_t kUninstall[] = L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Uninstall";

        struct Key   // read-only, closed on scope exit
        {
            HKEY h = nullptr;
            Key(HKEY root, const std::wstring& sub, REGSAM view)
            {
                if (::RegOpenKeyExW(root, sub.c_str(), 0, KEY_READ | view, &h) != ERROR_SUCCESS)
                    h = nullptr;
            }
            ~Key() { if (h) ::RegCloseKey(h); }
            Key(const Key&) = delete;
            Key& operator=(const Key&) = delete;
            explicit operator bool() const noexcept { return h != nullptr; }
        };

        // REG_SZ / REG_EXPAND_SZ (RRF_NOEXPAND: we expand ourselves, so a value's
        // type is never refused). `value` null = the key's default value.
        std::optional<std::wstring> ReadString(HKEY key, const wchar_t* value)
        {
            const DWORD flags = RRF_RT_REG_SZ | RRF_RT_REG_EXPAND_SZ | RRF_NOEXPAND;
            DWORD type = 0;
            DWORD bytes = 0;
            if (::RegGetValueW(key, nullptr, value, flags, &type, nullptr, &bytes) != ERROR_SUCCESS || bytes < sizeof(wchar_t))
                return std::nullopt;
            std::wstring s(bytes / sizeof(wchar_t), L'\0');
            if (::RegGetValueW(key, nullptr, value, flags, &type, s.data(), &bytes) != ERROR_SUCCESS)
                return std::nullopt;
            s.resize(bytes / sizeof(wchar_t));
            while (!s.empty() && s.back() == L'\0')
                s.pop_back();
            if (type == REG_EXPAND_SZ)
            {
                const DWORD n = ::ExpandEnvironmentStringsW(s.c_str(), nullptr, 0);
                if (n > 0)
                {
                    std::wstring expanded(n, L'\0');
                    const DWORD got = ::ExpandEnvironmentStringsW(s.c_str(), expanded.data(), n);
                    expanded.resize(got > 0 ? got - 1 : 0);   // got counts the terminator
                    s = std::move(expanded);
                }
            }
            return s;
        }

        std::wstring Unquote(std::wstring s)
        {
            while (!s.empty() && std::iswspace(static_cast<wint_t>(s.back()))) s.pop_back();
            while (!s.empty() && std::iswspace(static_cast<wint_t>(s.front()))) s.erase(s.begin());
            if (s.size() >= 2 && s.front() == L'"' && s.back() == L'"')
                s = s.substr(1, s.size() - 2);
            return s;
        }
    }

    std::optional<std::filesystem::path> WindowsInstalledAppProbe::AppPath(std::wstring_view exeName) const
    {
        const std::wstring sub = std::wstring(kAppPaths) + std::wstring(exeName);
        const std::pair<HKEY, REGSAM> places[] = {
            { HKEY_CURRENT_USER, REGSAM{} }, { HKEY_LOCAL_MACHINE, KEY_WOW64_64KEY }, { HKEY_LOCAL_MACHINE, KEY_WOW64_32KEY },
        };
        for (const auto& [root, view] : places)
        {
            const Key key(root, sub, view);
            if (!key)
                continue;
            if (const std::optional<std::wstring> v = ReadString(key.h, nullptr); v && !v->empty())
                return std::filesystem::path(Unquote(*v));
        }
        return std::nullopt;
    }

    std::vector<UninstallEntry> WindowsInstalledAppProbe::UninstallEntries() const
    {
        std::vector<UninstallEntry> out;
        const std::pair<HKEY, REGSAM> places[] = {
            { HKEY_LOCAL_MACHINE, KEY_WOW64_64KEY }, { HKEY_LOCAL_MACHINE, KEY_WOW64_32KEY }, { HKEY_CURRENT_USER, REGSAM{} },
        };
        for (const auto& [root, view] : places)
        {
            const Key parent(root, kUninstall, view);
            if (!parent)
                continue;
            for (DWORD i = 0;; ++i)
            {
                wchar_t name[256];   // registry key names are at most 255 characters
                DWORD len = static_cast<DWORD>(std::size(name));
                const LSTATUS st = ::RegEnumKeyExW(parent.h, i, name, &len, nullptr, nullptr, nullptr, nullptr);
                if (st == ERROR_NO_MORE_ITEMS)
                    break;
                if (st != ERROR_SUCCESS)
                    continue;
                const Key sub(parent.h, std::wstring(name, len), view);
                if (!sub)
                    continue;
                UninstallEntry e;
                e.displayName = ReadString(sub.h, L"DisplayName").value_or(L"");
                if (e.displayName.empty())
                    continue;
                e.installLocation = Unquote(ReadString(sub.h, L"InstallLocation").value_or(L""));
                e.displayIcon = ReadString(sub.h, L"DisplayIcon").value_or(L"");
                out.push_back(std::move(e));
            }
        }
        return out;
    }
#else
    std::optional<std::filesystem::path> WindowsInstalledAppProbe::AppPath(std::wstring_view) const { return std::nullopt; }
    std::vector<UninstallEntry> WindowsInstalledAppProbe::UninstallEntries() const { return {}; }
#endif
}
