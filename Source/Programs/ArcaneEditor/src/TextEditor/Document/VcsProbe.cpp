// Source/Programs/ArcaneEditor/src/TextEditor/Document/VcsProbe.cpp
#include "TextEditor/Document/VcsProbe.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <fstream>
#include <optional>
#include <sstream>
#include <utility>
#include <vector>

#ifdef _WIN32   // R3-10: only the Perforce registry fallback is Win32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <Windows.h>
#endif

namespace Arcane::Editor
{
    namespace fs = std::filesystem;
    namespace
    {
        char Fold(char c) { return static_cast<char>(std::tolower(static_cast<unsigned char>(c))); }

        // Glob over one path: '*' and '?' never cross '/', "**" crosses
        // directories, [..] classes (with '!' or '^' negation and ranges).
        bool Glob(std::string_view p, std::string_view s)
        {
            if (p.empty()) return s.empty();
            if (p.starts_with("**"))
            {
                std::string_view rest = p.substr(2);
                if (rest.starts_with('/')) rest.remove_prefix(1);
                for (std::size_t i = 0; i <= s.size(); ++i)
                    if ((i == 0 || s[i - 1] == '/' || rest.empty()) && Glob(rest, s.substr(i))) return true;
                return false;
            }
            if (p[0] == '*')
            {
                for (std::size_t i = 0; i <= s.size(); ++i)
                {
                    if (Glob(p.substr(1), s.substr(i))) return true;
                    if (i < s.size() && s[i] == '/') break;
                }
                return false;
            }
            if (s.empty()) return false;
            if (p[0] == '?') return s[0] != '/' && Glob(p.substr(1), s.substr(1));
            if (p[0] == '[')
            {
                const std::size_t close = p.find(']', 1);
                if (close != std::string_view::npos)
                {
                    std::string_view cls = p.substr(1, close - 1);
                    const bool neg = !cls.empty() && (cls[0] == '!' || cls[0] == '^');
                    if (neg) cls.remove_prefix(1);
                    bool hit = false;
                    for (std::size_t i = 0; i < cls.size(); ++i)
                    {
                        if (i + 2 < cls.size() && cls[i + 1] == '-')
                        {
                            if (Fold(s[0]) >= Fold(cls[i]) && Fold(s[0]) <= Fold(cls[i + 2])) hit = true;
                            i += 2;
                        }
                        else if (Fold(s[0]) == Fold(cls[i])) hit = true;
                    }
                    return hit != neg && s[0] != '/' && Glob(p.substr(close + 1), s.substr(1));
                }
            }
            if (p[0] == '\\' && p.size() > 1) return Fold(p[1]) == Fold(s[0]) && Glob(p.substr(2), s.substr(1));
            return Fold(p[0]) == Fold(s[0]) && Glob(p.substr(1), s.substr(1));
        }

        std::string ReadText(const fs::path& p)
        {
            std::ifstream f(p, std::ios::binary);
            std::stringstream ss;
            ss << f.rdbuf();
            return ss.str();
        }

        bool IsDir(const fs::path& p) { std::error_code ec; return fs::is_directory(p, ec); }
        bool Exists(const fs::path& p) { std::error_code ec; return fs::exists(p, ec); }

        // A Lore workspace marker: a directory named .lore or .urc in any
        // ASCII case. NTFS lookups are case-insensitive already; a
        // case-sensitive file system (R3-10: Linux, case-sensitive APFS) needs
        // ONE listing of `dir` for both names.
        bool HasLoreDir(const fs::path& dir)
        {
#ifdef _WIN32
            return IsDir(dir / ".lore") || IsDir(dir / ".urc");
#else
            if (IsDir(dir / ".lore") || IsDir(dir / ".urc")) return true;
            std::error_code ec;
            for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec))
            {
                const std::string n = it->path().filename().string();
                auto is = [&n](std::string_view name) {
                    return n.size() == name.size() &&
                           std::equal(n.begin(), n.end(), name.begin(), [](char a, char b) { return Fold(a) == Fold(b); });
                };
                if ((is(".lore") || is(".urc")) && it->is_directory(ec)) return true;
            }
            return false;
#endif
        }

        // The gitdir a `.git` FILE points at ("gitdir: <path>", relative to the
        // file's directory), or empty when the file is missing or garbled.
        fs::path ResolveGitFile(const fs::path& gitFile)
        {
            std::istringstream in(ReadText(gitFile));
            std::string line;
            if (!std::getline(in, line)) return {};
            if (!line.empty() && line.back() == '\r') line.pop_back();
            constexpr std::string_view kPrefix = "gitdir:";
            if (line.size() <= kPrefix.size() || line.compare(0, kPrefix.size(), kPrefix) != 0) return {};
            std::size_t b = kPrefix.size();
            while (b < line.size() && (line[b] == ' ' || line[b] == '\t')) ++b;
            std::size_t e = line.size();
            while (e > b && (line[e - 1] == ' ' || line[e - 1] == '\t')) --e;
            if (b >= e) return {};
            fs::path dir = fs::u8path(line.substr(b, e - b));
            if (dir.is_relative()) dir = gitFile.parent_path() / dir;
            std::error_code ec;
            if (!fs::is_directory(dir, ec)) return {};
            return dir;
        }

        // $GIT_DIR/info/attributes for a `.git` directory or file: a worktree's
        // gitdir names the shared repository in its `commondir` file (relative
        // to the gitdir), and info/attributes lives there.
        fs::path InfoAttributesPath(const fs::path& git)
        {
            fs::path gitDir = git;
            if (!IsDir(git)) gitDir = ResolveGitFile(git);
            if (gitDir.empty()) return {};
            fs::path common = gitDir;
            if (const fs::path cd = gitDir / "commondir"; Exists(cd))
            {
                std::string t = ReadText(cd);
                while (!t.empty() && (t.back() == '\n' || t.back() == '\r' || t.back() == ' ' || t.back() == '\t')) t.pop_back();
                if (!t.empty())
                {
                    fs::path c = fs::u8path(t);
                    common = c.is_relative() ? gitDir / c : c;
                }
            }
            return common / "info" / "attributes";
        }

        std::string Rel(const fs::path& from, const fs::path& file)
        {
            std::error_code ec;
            return fs::relative(file, from, ec).generic_string();
        }
    }

    bool GitPatternMatches(std::string_view pattern, std::string_view relPath)
    {
        std::string_view pat = pattern;
        if (pat.ends_with('/')) return false;                 // a directory pattern: gitattributes never matches files by it
        const bool anchored = pat.find('/') != std::string_view::npos;
        if (pat.starts_with('/')) pat.remove_prefix(1);
        if (anchored) return Glob(pat, relPath);
        const std::size_t slash = relPath.rfind('/');
        return Glob(pat, slash == std::string_view::npos ? relPath : relPath.substr(slash + 1));
    }

    bool GitLfsLockable(std::string_view text, const fs::path& attrDir, const fs::path& file)
    {
        const std::string rel = Rel(attrDir, file);
        if (rel.empty() || rel.starts_with("..")) return false;
        std::istringstream in{ std::string(text) };
        for (std::string line; std::getline(in, line);)
        {
            if (!line.empty() && line.back() == '\r') line.pop_back();
            std::istringstream words(line);
            std::string pattern;
            if (!(words >> pattern) || pattern.starts_with('#')) continue;
            bool lockable = false;
            for (std::string a; words >> a;)
                if (a == "lockable" || a == "lockable=true") lockable = true;   // -lockable / !lockable: not set (git-lfs skips them)
            if (lockable && GitPatternMatches(pattern, rel)) return true;
        }
        return false;
    }

    namespace
    {
        // One Perforce variable, resolved as p4 does: the environment, then
        // `p4 set` (per user), then `p4 set -s` (per machine). Off Windows
        // (R3-10) only the environment is read.
        std::optional<std::string> P4Variable(const char* name, [[maybe_unused]] const wchar_t* wideName)
        {
            if (const char* v = std::getenv(name); v && *v)
                return std::string(v);
#ifdef _WIN32
            const std::pair<HKEY, const wchar_t*> keys[] = {
                { HKEY_CURRENT_USER, L"Software\\Perforce\\environment" },
                { HKEY_LOCAL_MACHINE, L"SOFTWARE\\Perforce\\environment" },
            };
            for (const auto& [root, sub] : keys)
            {
                wchar_t buf[512]{};
                DWORD bytes = sizeof(buf);
                if (::RegGetValueW(root, sub, wideName, RRF_RT_REG_SZ, nullptr, buf, &bytes) == ERROR_SUCCESS && buf[0] != L'\0')
                {
                    // explicit non-throwing wide -> UTF-8 (fs::path::string() is ANSI and may throw)
                    const int n = ::WideCharToMultiByte(CP_UTF8, 0, buf, -1, nullptr, 0, nullptr, nullptr);
                    if (n <= 1) continue;
                    std::string out(static_cast<std::size_t>(n), '\0');
                    ::WideCharToMultiByte(CP_UTF8, 0, buf, -1, out.data(), n, nullptr, nullptr);
                    out.resize(static_cast<std::size_t>(n) - 1);
                    return out;
                }
            }
#endif
            return std::nullopt;
        }
    }

    VcsProbeEnv VcsProbeEnv::FromSystem()
    {
        VcsProbeEnv env;
        env.p4config = P4Variable("P4CONFIG", L"P4CONFIG");
        env.p4client = P4Variable("P4CLIENT", L"P4CLIENT");
        env.p4port   = P4Variable("P4PORT", L"P4PORT");
        return env;
    }

    VcsGuess ProbeVcs(const fs::path& file, const VcsProbeEnv& env)
    {
        std::error_code ec;
        fs::path dir = fs::absolute(file, ec).parent_path();
        std::vector<fs::path> walked;                              // the file's dir upward, for .gitattributes
        while (!dir.empty())
        {
            walked.push_back(dir);
            const fs::path git = dir / ".git";
            const bool hasGit = Exists(git);                      // directory OR gitfile
            bool lockable = false;
            if (hasGit)
            {
                for (const fs::path& d : walked)                   // every .gitattributes between file and root
                    if (const fs::path a = d / ".gitattributes"; Exists(a) && GitLfsLockable(ReadText(a), d, file))
                        lockable = true;
                if (const fs::path info = InfoAttributesPath(git); !info.empty() && Exists(info) && GitLfsLockable(ReadText(info), dir, file))
                    lockable = true;
            }
            const bool p4 = (env.p4config && Exists(dir / *env.p4config)) || Exists(dir / ".p4config");
            const bool unity = IsDir(dir / ".plastic") &&
                               (Exists(dir / ".plastic" / "plastic.workspace") || Exists(dir / ".plastic" / "plastic.selector"));
            const bool lore = HasLoreDir(dir);   // any ASCII case (Lore's get_repository_path)
            if (hasGit && lockable) return { VcsKind::GitLfsLockable, dir, ".gitattributes lockable" };
            if (p4)                 return { VcsKind::Perforce, dir, env.p4config.value_or(".p4config") };
            if (unity)              return { VcsKind::UnityVcs, dir, ".plastic" };
            if (lore)               return { VcsKind::Lore, dir, ".lore" };
            if (hasGit)             return { VcsKind::Git, dir, ".git" };
            const fs::path parent = dir.parent_path();
            if (parent == dir) break;
            dir = parent;
        }
        // No marker anywhere up the walk. A machine with a Perforce client
        // configured (p4 set / P4V / the environment, no config file in the
        // tree -- finding 6.15) makes Perforce the likely reason a file is
        // read-only. Its root is on the server, so it stays empty.
        if (env.p4client) return { VcsKind::Perforce, {}, "P4CLIENT=" + *env.p4client };
        if (env.p4port)   return { VcsKind::Perforce, {}, "P4PORT=" + *env.p4port };
        return {};
    }
}
