#pragma once
// D14 (text editor spec s5.3): a read-only file in a game project usually
// means LOCKED BY SOURCE CONTROL. VcsProbe walks up from a file and names the
// likely VCS so the save banner can word itself; it never runs a VCS tool.
// It is the seam the source-control spec (s12.3: git first, then Lore) extends.
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

namespace Arcane::Editor
{
    enum class VcsKind : std::uint8_t { None, Git, GitLfsLockable, Perforce, Lore, UnityVcs };

    struct VcsGuess
    {
        VcsKind               kind = VcsKind::None;
        std::filesystem::path root;     // the directory holding the marker
        std::string           detail;   // e.g. the P4CONFIG file name, the matching .gitattributes
    };

    struct VcsProbeEnv
    {
        std::optional<std::string> p4config;   // P4CONFIG's value; nullopt = unset
        std::optional<std::string> p4client;   // P4CLIENT (a configured Perforce workspace)
        std::optional<std::string> p4port;     // P4PORT (a configured Perforce server)
        // Each: the environment variable, else `p4 set` (HKCU\Software\Perforce\environment),
        // else `p4 set -s` (HKLM\SOFTWARE\Perforce\environment) -- p4's own order.
        static VcsProbeEnv FromSystem();
    };

    [[nodiscard]] VcsGuess ProbeVcs(const std::filesystem::path& file, const VcsProbeEnv& env);
    // gitignore-style pattern against a '/'-separated path relative to the attributes file's directory.
    [[nodiscard]] bool GitPatternMatches(std::string_view pattern, std::string_view relPath);
    // git-lfs semantics: any line whose pattern matches and which SETS lockable.
    [[nodiscard]] bool GitLfsLockable(std::string_view attributesText, const std::filesystem::path& attrDir,
                                      const std::filesystem::path& file);
}
