// Tests/ArcaneTests/src/Text/VcsProbeTest.cpp
#include <catch2/catch_test_macros.hpp>

#include "Helpers/TestEnvironment.hpp"   // Arcane::Test::EnvOverride (portable _putenv_s / setenv)
#include "TextEditor/Document/VcsProbe.hpp"

#include <cstdlib>       // std::getenv
#include <filesystem>
#include <fstream>
#include <optional>
#include <string>

using namespace Arcane::Editor;
namespace fs = std::filesystem;

namespace
{
    // NOT the suite's TEMP: the gate sets TEMP to <worktree>\.tmp-tests, which
    // sits inside the Arcane-texted git worktree, so every probe there would
    // find that .git. %LOCALAPPDATA%\Temp is wrapped by no repository; Root()
    // proves it per fixture before any check runs. Off Windows (R3-10) the
    // system temp directory (/tmp, $TMPDIR) plays that role.
    fs::path ProbeBase()
    {
#ifdef _WIN32
        const char* lad = std::getenv("LOCALAPPDATA");
        if (lad == nullptr || *lad == '\0')   // no LOCALAPPDATA: the system temp stands in (Root() still proves it marker-free)
            return fs::temp_directory_path() / "arcane-vcsprobe";
        return fs::path(lad) / "Temp" / "arcane-vcsprobe";
#else
        return fs::temp_directory_path() / "arcane-vcsprobe";
#endif
    }
    fs::path Root(const char* name)
    {
        const fs::path r = ProbeBase() / name;
        fs::remove_all(r);
        fs::create_directories(r);
        const fs::path probe = r / "pollution-probe.txt";
        std::ofstream(probe) << "x";
        INFO("a VCS marker sits above " << r.string() << " -- the fixtures need a marker-free ancestry");
        REQUIRE(ProbeVcs(probe, VcsProbeEnv{}).kind == VcsKind::None);
        fs::remove(probe);
        return r;
    }
    void Put(const fs::path& p, std::string_view text = "x")
    {
        fs::create_directories(p.parent_path());
        std::ofstream(p, std::ios::binary) << text;
    }
    const VcsProbeEnv kNoP4{};
}

TEST_CASE("vcs probe: git patterns follow gitignore placement rules", "[text-vcs]")
{
    CHECK(GitPatternMatches("*.psd", "art/deep/hero.psd"));          // no slash: basename at any depth
    CHECK(GitPatternMatches("*.PSD", "art/hero.psd"));               // case-insensitive (Windows core.ignorecase)
    CHECK_FALSE(GitPatternMatches("*.psd", "art/hero.png"));
    CHECK(GitPatternMatches("/art/*.psd", "art/hero.psd"));          // leading slash: anchored
    CHECK_FALSE(GitPatternMatches("/art/*.psd", "x/art/hero.psd"));
    CHECK(GitPatternMatches("art/*.psd", "art/hero.psd"));           // a middle slash anchors too
    CHECK_FALSE(GitPatternMatches("art/*.psd", "art/sub/hero.psd")); // '*' never crosses '/'
    CHECK(GitPatternMatches("art/**/*.psd", "art/a/b/hero.psd"));
    CHECK(GitPatternMatches("**/maps/*.umap", "Content/maps/l1.umap"));
    CHECK(GitPatternMatches("Content/**", "Content/a/b.uasset"));
    CHECK(GitPatternMatches("hero?.psd", "hero1.psd"));
    CHECK(GitPatternMatches("hero[0-9].psd", "hero7.psd"));
    CHECK_FALSE(GitPatternMatches("art/", "art"));                   // a directory pattern never matches a file
    CHECK_FALSE(GitPatternMatches("art/", "art/hero.psd"));
}

TEST_CASE("vcs probe: Git LFS lockable patterns (git-lfs semantics)", "[text-vcs]")
{
    const fs::path root = Root("lfs");
    const std::string attrs =
        "*.txt text\n"
        "*.psd filter=lfs diff=lfs merge=lfs -text lockable\n"
        "Maps/*.umap filter=lfs diff=lfs merge=lfs -text lockable\n"
        "*.png filter=lfs diff=lfs merge=lfs -text -lockable\n";
    CHECK(GitLfsLockable(attrs, root, root / "art" / "hero.psd"));
    CHECK(GitLfsLockable(attrs, root, root / "Maps" / "l1.umap"));
    CHECK_FALSE(GitLfsLockable(attrs, root, root / "Other" / "Maps" / "l1.umap"));   // anchored pattern
    CHECK_FALSE(GitLfsLockable(attrs, root, root / "a.png"));                       // -lockable is not "set"
    CHECK_FALSE(GitLfsLockable(attrs, root, root / "notes.txt"));
    CHECK_FALSE(GitLfsLockable("# *.psd lockable\n", root, root / "a.psd"));        // comments
}

TEST_CASE("vcs probe: each VCS is identified from a temp-directory fixture", "[text-vcs]")
{
    SECTION("git LFS lockable")
    {
        const fs::path r = Root("git-lfs");
        fs::create_directories(r / ".git");
        Put(r / ".gitattributes", "*.psd filter=lfs diff=lfs merge=lfs -text lockable\n");
        Put(r / "art" / "hero.psd");
        Put(r / "art" / "readme.md");
        CHECK(ProbeVcs(r / "art" / "hero.psd", kNoP4).kind == VcsKind::GitLfsLockable);
        CHECK(ProbeVcs(r / "art" / "readme.md", kNoP4).kind == VcsKind::Git);
    }
    SECTION("git LFS lockable from a nested .gitattributes and from .git/info/attributes")
    {
        const fs::path r = Root("git-lfs-nested");
        fs::create_directories(r / ".git" / "info");
        Put(r / ".git" / "info" / "attributes", "*.wav lockable\n");
        Put(r / "Content" / ".gitattributes", "*.uasset lockable\n");
        Put(r / "Content" / "a.uasset");
        Put(r / "Content" / "b.wav");
        Put(r / "a.uasset");
        CHECK(ProbeVcs(r / "Content" / "a.uasset", kNoP4).kind == VcsKind::GitLfsLockable);
        CHECK(ProbeVcs(r / "Content" / "b.wav", kNoP4).kind == VcsKind::GitLfsLockable);
        CHECK(ProbeVcs(r / "a.uasset", kNoP4).kind == VcsKind::Git);       // the nested file's patterns are relative to Content/
    }
    SECTION(".git as a FILE (worktree / submodule)")
    {
        const fs::path r = Root("git-file");
        Put(r / ".git", "gitdir: D:/elsewhere/.git/worktrees/x\n");
        Put(r / "a.txt");
        CHECK(ProbeVcs(r / "a.txt", kNoP4).kind == VcsKind::Git);
    }
    SECTION("gitfile worktree shape: gitdir + commondir -> the common info/attributes lockable rule")
    {
        const fs::path r = Root("git-worktree");
        fs::create_directories(r / "main.git" / "info");
        Put(r / "main.git" / "info" / "attributes", "*.wav lockable\n");
        Put(r / "main.git" / "worktrees" / "wt" / "commondir", "../..\n");
        Put(r / "wt" / ".git", "gitdir: ../main.git/worktrees/wt\n");
        Put(r / "wt" / "a.wav");
        Put(r / "wt" / "a.txt");
        CHECK(ProbeVcs(r / "wt" / "a.wav", kNoP4).kind == VcsKind::GitLfsLockable);
        CHECK(ProbeVcs(r / "wt" / "a.txt", kNoP4).kind == VcsKind::Git);
    }
    SECTION("gitfile submodule shape: no commondir, the gitdir's own info/attributes")
    {
        const fs::path r = Root("git-submodule");
        Put(r / "super" / ".git" / "modules" / "sub" / "info" / "attributes", "*.wav lockable\n");
        Put(r / "super" / "sub" / ".git", "gitdir: ../.git/modules/sub\n");
        Put(r / "super" / "sub" / "a.wav");
        CHECK(ProbeVcs(r / "super" / "sub" / "a.wav", kNoP4).kind == VcsKind::GitLfsLockable);
    }
    SECTION("garbled, empty or dangling gitfile is plain Git, never an error")
    {
        const fs::path r = Root("git-garbled");
        Put(r / "a" / ".git", "not a gitdir line\n");
        Put(r / "a" / "f.wav");
        CHECK(ProbeVcs(r / "a" / "f.wav", kNoP4).kind == VcsKind::Git);
        Put(r / "b" / ".git", "");
        Put(r / "b" / "f.wav");
        CHECK(ProbeVcs(r / "b" / "f.wav", kNoP4).kind == VcsKind::Git);
        Put(r / "c" / ".git", "gitdir: ../nowhere\n");
        Put(r / "c" / "f.wav");
        CHECK(ProbeVcs(r / "c" / "f.wav", kNoP4).kind == VcsKind::Git);
    }
    SECTION("same directory: lockable git beats Perforce, Unity beats Lore, !lockable is not set")
    {
        const fs::path r = Root("prec");
        fs::create_directories(r / ".git");
        Put(r / ".gitattributes", "*.psd lockable\n*.png -lockable\n");
        Put(r / ".p4config");
        Put(r / "a.psd");
        Put(r / "a.png");
        CHECK(ProbeVcs(r / "a.psd", kNoP4).kind == VcsKind::GitLfsLockable);
        CHECK(ProbeVcs(r / "a.png", kNoP4).kind == VcsKind::Perforce);
        const fs::path r2 = Root("prec-unity-lore");
        Put(r2 / ".plastic" / "plastic.workspace");
        fs::create_directories(r2 / ".lore");
        Put(r2 / "a.txt");
        CHECK(ProbeVcs(r2 / "a.txt", kNoP4).kind == VcsKind::UnityVcs);
    }
    SECTION("Perforce via .p4config, and via a custom P4CONFIG name")
    {
        const fs::path r = Root("p4");
        Put(r / ".p4config", "P4CLIENT=ws\n");
        Put(r / "Source" / "a.ini");
        CHECK(ProbeVcs(r / "Source" / "a.ini", kNoP4).kind == VcsKind::Perforce);
        const fs::path r2 = Root("p4-custom");
        Put(r2 / "p4.cfg", "P4CLIENT=ws\n");
        Put(r2 / "b.ini");
        CHECK(ProbeVcs(r2 / "b.ini", VcsProbeEnv{ "p4.cfg" }).kind == VcsKind::Perforce);
        CHECK(ProbeVcs(r2 / "b.ini", kNoP4).kind == VcsKind::None);
    }
    SECTION("Lore: a .lore directory, the legacy .urc, any case; a .lore FILE is not a workspace")
    {
        const fs::path r = Root("lore");
        fs::create_directories(r / ".lore");
        Put(r / "a.json");
        CHECK(ProbeVcs(r / "a.json", kNoP4).kind == VcsKind::Lore);
        const fs::path r2 = Root("urc");
        fs::create_directories(r2 / ".URC");
        Put(r2 / "a.json");
        CHECK(ProbeVcs(r2 / "a.json", kNoP4).kind == VcsKind::Lore);
        const fs::path r3 = Root("lore-file");
        Put(r3 / ".lore");
        Put(r3 / "a.json");
        CHECK(ProbeVcs(r3 / "a.json", kNoP4).kind == VcsKind::None);
    }
    SECTION("Unity Version Control: .plastic with plastic.workspace; an empty .plastic is not enough")
    {
        const fs::path r = Root("plastic");
        Put(r / ".plastic" / "plastic.workspace", "ws\n");
        Put(r / "Assets" / "a.prefab");
        CHECK(ProbeVcs(r / "Assets" / "a.prefab", kNoP4).kind == VcsKind::UnityVcs);
        const fs::path r2 = Root("plastic-empty");
        fs::create_directories(r2 / ".plastic");
        Put(r2 / "a.prefab");
        CHECK(ProbeVcs(r2 / "a.prefab", kNoP4).kind == VcsKind::None);
    }
    SECTION("nearest workspace wins; same directory: lockable git > Perforce > Unity > Lore > git")
    {
        const fs::path r = Root("nested");
        Put(r / ".p4config");
        fs::create_directories(r / "sub" / ".git");
        Put(r / "sub" / "a.txt");
        CHECK(ProbeVcs(r / "sub" / "a.txt", kNoP4).kind == VcsKind::Git);
        const fs::path r2 = Root("same-dir");
        fs::create_directories(r2 / ".git");
        Put(r2 / ".p4config");
        Put(r2 / "a.txt");
        CHECK(ProbeVcs(r2 / "a.txt", kNoP4).kind == VcsKind::Perforce);
    }
    SECTION("none found")
    {
        const fs::path r = Root("none");
        Put(r / "a.txt");
        const VcsGuess g = ProbeVcs(r / "a.txt", kNoP4);
        CHECK(g.kind == VcsKind::None);
    }
    SECTION("Perforce from p4 set / the environment, with no marker file in the tree (finding 6.15)")
    {
        const fs::path r = Root("p4-env");
        Put(r / "Source" / "a.ini");
        VcsProbeEnv client;
        client.p4client = "arcane-ws";
        const VcsGuess g = ProbeVcs(r / "Source" / "a.ini", client);
        CHECK(g.kind == VcsKind::Perforce);
        CHECK(g.root.empty());                                         // the client root is on the server
        CHECK(g.detail == "P4CLIENT=arcane-ws");
        VcsProbeEnv port;
        port.p4port = "ssl:perforce.example:1666";
        CHECK(ProbeVcs(r / "Source" / "a.ini", port).kind == VcsKind::Perforce);
        CHECK(ProbeVcs(r / "Source" / "a.ini", port).detail == "P4PORT=ssl:perforce.example:1666");
    }
    SECTION("a marker on the walk beats a configured Perforce client")
    {
        const fs::path r = Root("p4-env-git");
        fs::create_directories(r / ".git");
        Put(r / "a.txt");
        VcsProbeEnv client;
        client.p4client = "arcane-ws";
        CHECK(ProbeVcs(r / "a.txt", client).kind == VcsKind::Git);
    }
}

TEST_CASE("vcs probe: FromSystem reads P4CLIENT / P4PORT / P4CONFIG from the environment first", "[text-vcs]")
{
    // EnvOverride restores whatever the machine had; never touches the registry.
    const Arcane::Test::EnvOverride g1("P4CLIENT", "arcane-env-ws");
    const Arcane::Test::EnvOverride g2("P4PORT", "perforce.example:1666");
    const Arcane::Test::EnvOverride g3("P4CONFIG", ".p4env");
    const VcsProbeEnv env = VcsProbeEnv::FromSystem();
    CHECK(env.p4client == std::optional<std::string>("arcane-env-ws"));
    CHECK(env.p4port == std::optional<std::string>("perforce.example:1666"));
    CHECK(env.p4config == std::optional<std::string>(".p4env"));
}
