#include "Project/Openers/ProgramLaunch.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <cwctype>
#include <system_error>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>   // CreateProcessW, GetEnvironmentVariableW, GetFileAttributesW
#endif

namespace Arcane::Editor::Openers
{
    namespace
    {
        std::string_view Trim(std::string_view s)
        {
            while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) s.remove_prefix(1);
            while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.remove_suffix(1);
            return s;
        }

        // ';' on Windows, ':' elsewhere -- the PATH list separator.
        std::vector<std::string_view> SplitPathList(std::string_view list)
        {
#ifdef _WIN32
            const char sep = ';';
#else
            const char sep = ':';
#endif
            std::vector<std::string_view> out;
            while (!list.empty())
            {
                const std::size_t at = list.find(sep);
                const std::string_view item = Trim(list.substr(0, at));
                if (!item.empty())
                    out.push_back(item);
                list = at == std::string_view::npos ? std::string_view() : list.substr(at + 1);
            }
            return out;
        }

        // "C:\x\a.exe:stream" names an alternate data stream; a ':' after the
        // root name never belongs in a program path.
        bool NamesAlternateStream(const std::filesystem::path& p)
        {
            return p.relative_path().wstring().find(L':') != std::wstring::npos;
        }
    }

    LaunchStartupWindow StartupWindowFor(const LaunchOptions& options) noexcept
    {
        LaunchStartupWindow w;
        if (options.hideWindow)
        {
            w.flags = 0x00000001u;   // STARTF_USESHOWWINDOW
            w.showWindow = 0u;       // SW_HIDE: the new console is created hidden
        }
        return w;
    }

    bool ProgramFileExists(const std::filesystem::path& path)
    {
        if (path.empty())
            return false;
#ifdef _WIN32
        const DWORD attrs = ::GetFileAttributesW(path.c_str());   // does not follow a reparse point
        return attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_DIRECTORY) == 0;
#else
        std::error_code ec;
        return std::filesystem::is_regular_file(path, ec);
#endif
    }

    bool IsBatchFile(const std::filesystem::path& exe)
    {
        std::wstring name = exe.filename().wstring();
        while (!name.empty() && (name.back() == L'.' || name.back() == L' '))
            name.pop_back();   // Win32 drops them: "x.cmd." runs x.cmd
        for (wchar_t& c : name)
            c = static_cast<wchar_t>(std::towlower(static_cast<wint_t>(c)));
        return name.ends_with(L".bat") || name.ends_with(L".cmd");
    }

    std::uint32_t LaunchCreationFlags(bool breakaway) noexcept
    {
#ifdef _WIN32
        return static_cast<std::uint32_t>(CREATE_NEW_CONSOLE) | (breakaway ? static_cast<std::uint32_t>(CREATE_BREAKAWAY_FROM_JOB) : 0u);
#else
        return 0x00000010u | (breakaway ? 0x01000000u : 0u);   // the Win32 values, for the pure test
#endif
    }

    bool RetryWithoutBreakaway(std::uint32_t win32Error) noexcept
    {
        return win32Error == 5u;   // ERROR_ACCESS_DENIED: the job lacks JOB_OBJECT_LIMIT_BREAKAWAY_OK
    }

    std::string ProcessPathVariable()
    {
#ifdef _WIN32
        const DWORD n = ::GetEnvironmentVariableW(L"PATH", nullptr, 0);
        if (n == 0)
            return {};
        std::wstring w(n, L'\0');
        const DWORD got = ::GetEnvironmentVariableW(L"PATH", w.data(), n);
        w.resize(got < n ? got : 0);   // got >= n: PATH grew between the calls; treat as unreadable
        return WideToUtf8(w);
#else
        const char* p = std::getenv("PATH");
        return p ? std::string(p) : std::string();
#endif
    }

    LaunchError ClassifyCreateProcessError(std::uint32_t win32Error) noexcept
    {
        switch (win32Error)
        {
            case 0:   return LaunchError::None;
            case 2:                                          // ERROR_FILE_NOT_FOUND
            case 3:   return LaunchError::ProgramNotFound;   // ERROR_PATH_NOT_FOUND
            case 5:   return LaunchError::AccessDenied;      // ERROR_ACCESS_DENIED
            case 193: return LaunchError::NotAProgram;       // ERROR_BAD_EXE_FORMAT
            case 740: return LaunchError::NeedsElevation;    // ERROR_ELEVATION_REQUIRED
            default:  return LaunchError::Failed;
        }
    }

    std::string DescribeLaunchError(LaunchError error)
    {
        switch (error)
        {
            case LaunchError::None:             return "launched";
            case LaunchError::NoProgram:        return "the entry names no program";
            case LaunchError::ProgramNotFound:  return "the program was not found";
            case LaunchError::BatchFileRefused: return "batch files are not launched (Windows re-parses their arguments "
                                                       "through cmd.exe, so a file name could not be quoted safely); "
                                                       "point the entry at the program's .exe";
            case LaunchError::TemplateError:    return "the arguments do not expand";
            case LaunchError::AccessDenied:     return "Windows denied access to the program";
            case LaunchError::NotAProgram:      return "the file is not a Windows program";
            case LaunchError::NeedsElevation:   return "the program asks to run as administrator; Arcane does not elevate";
            case LaunchError::Failed:           return "Windows could not start the program";
            case LaunchError::Unsupported:      return "not supported on this platform (custom programs launch on Windows only in v1)";
        }
        return "unknown launch error";
    }

    std::filesystem::path ResolveProgram(std::string_view exe, std::string_view searchPath)
    {
        const std::filesystem::path p(Utf8ToWide(Trim(exe)));
        if (p.empty() || NamesAlternateStream(p))
            return {};
        if (p.is_absolute())
            return ProgramFileExists(p) ? p.lexically_normal() : std::filesystem::path{};
        if (p.has_parent_path())
            return {};   // "tools\x.exe": relative to what? refused, never resolved against an unknown cwd
        for (const std::string_view dir : SplitPathList(searchPath))
        {
            const std::filesystem::path base(Utf8ToWide(dir));
            const std::filesystem::path verbatim = base / p;
            if (ProgramFileExists(verbatim))
                return verbatim.lexically_normal();
            std::filesystem::path withExe = verbatim;
            withExe += L".EXE";
            if (ProgramFileExists(withExe))
                return withExe.lexically_normal();
        }
        return {};
    }

    std::filesystem::path ResolveProgram(std::string_view exe)
    {
        return ResolveProgram(exe, ProcessPathVariable());
    }

    LaunchResult LaunchCustomEditor(const CustomEditor& editor, const TemplateContext& context, const LaunchOptions& options)
    {
        LaunchResult r;
        if (Trim(editor.exe).empty())
        {
            r.error = LaunchError::NoProgram;
            r.message = DescribeLaunchError(r.error);
            return r;
        }
        const std::filesystem::path exe = ResolveProgram(editor.exe);
        if (exe.empty())
        {
            r.error = LaunchError::ProgramNotFound;
            r.message = "'" + editor.exe + "' was not found (not an existing file, and not on PATH)";
            return r;
        }
        if (IsBatchFile(exe))
        {
            r.error = LaunchError::BatchFileRefused;
            r.message = DescribeLaunchError(r.error);
            return r;
        }
        const ExpandedArgs args = ExpandTemplate(EffectiveArgs(editor), context);
        if (!args.Ok())
        {
            r.error = LaunchError::TemplateError;
            r.message = args.error;
            return r;
        }
#ifdef _WIN32
        std::wstring cmd = BuildCommandLine(exe, args.argv);   // lpCommandLine must be mutable
        std::error_code ec;
        const std::filesystem::path cwd =
            (!context.project.empty() && std::filesystem::is_directory(context.project, ec)) ? context.project : exe.parent_path();
        const std::wstring cwdText = cwd.wstring();
        STARTUPINFOW si{};
        si.cb = sizeof(si);
        const LaunchStartupWindow window = StartupWindowFor(options);
        si.dwFlags = static_cast<DWORD>(window.flags);
        si.wShowWindow = static_cast<WORD>(window.showWindow);
        PROCESS_INFORMATION pi{};
        // Break away from the editor's job (finding 7.6) so a kill-on-close job
        // does not take the program down with the editor; a job that forbids
        // breakaway answers ERROR_ACCESS_DENIED, and the launch goes again
        // without the flag (CreateProcessW may rewrite lpCommandLine: rebuild it).
        BOOL ok = ::CreateProcessW(exe.c_str(), cmd.data(), nullptr, nullptr, FALSE, LaunchCreationFlags(true), nullptr,
                                   cwdText.empty() ? nullptr : cwdText.c_str(), &si, &pi);
        if (!ok && RetryWithoutBreakaway(::GetLastError()))
        {
            cmd = BuildCommandLine(exe, args.argv);
            ok = ::CreateProcessW(exe.c_str(), cmd.data(), nullptr, nullptr, FALSE, LaunchCreationFlags(false), nullptr,
                                  cwdText.empty() ? nullptr : cwdText.c_str(), &si, &pi);
        }
        if (!ok)
        {
            const DWORD e = ::GetLastError();
            r.error = ClassifyCreateProcessError(e);
            r.message = DescribeLaunchError(r.error) + " (Windows error " + std::to_string(e) + ")";
            return r;
        }
        r.processId = pi.dwProcessId;
        ::CloseHandle(pi.hThread);
        ::CloseHandle(pi.hProcess);
        return r;
#else
        (void)options;
        r.error = LaunchError::Unsupported;
        r.message = DescribeLaunchError(r.error);
        return r;
#endif
    }
}
