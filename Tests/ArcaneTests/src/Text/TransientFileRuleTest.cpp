// Text editor TE2-1 (spec s5.3): a save's `.arctmp~` temp and backup never reach
// the asset registry, mid-session discovery or the cook -- one shared predicate.
#include <catch2/catch_test_macros.hpp>

#include "Project/ContentDiscovery.hpp"

#include <Arcane/Project/AssetRegistry.hpp>
#include <Arcane/IO/TransientFiles.hpp>

#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>

namespace
{
    struct ScratchDir
    {
        std::filesystem::path dir;
        explicit ScratchDir(const char* name) : dir(std::filesystem::temp_directory_path() / name)
        {
            std::error_code ec;
            std::filesystem::remove_all(dir, ec);
            std::filesystem::create_directories(dir);
        }
        ~ScratchDir()
        {
            std::error_code ec;
            std::filesystem::remove_all(dir, ec);
        }
    };

    void WriteAll(const std::filesystem::path& p, std::string_view bytes)
    {
        std::ofstream(p, std::ios::binary).write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    }

    std::string ReadAll(const std::filesystem::path& p)
    {
        std::ifstream in(p, std::ios::binary);
        return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    }
}

TEST_CASE("transient save files: the .arctmp~ predicate matches the file name, never a folder", "[text-io]")
{
    CHECK(Arcane::IsTransientSaveFile("C:/proj/Content/a.json.arctmp~1234-1"));
    CHECK(Arcane::IsTransientSaveFile("a.md.arctmp~1-2.bak"));                       // the ReplaceFileW backup
    CHECK(Arcane::IsTransientSaveFile(std::filesystem::path(u8"\u00e9t\u00e9.txt.arctmp~9-9")));   // u8, not L: portable (R3-10)
    CHECK(Arcane::IsTransientSaveFile("x.arctmp~7-1.json"));
    CHECK_FALSE(Arcane::IsTransientSaveFile("a.json"));
    CHECK_FALSE(Arcane::IsTransientSaveFile("a.arctmp"));                              // no tilde: not the marker
    CHECK_FALSE(Arcane::IsTransientSaveFile("C:/odd.arctmp~/a.json"));                 // a folder name does not count
    CHECK(Arcane::kTransientSaveMarker == ".arctmp~");
}

TEST_CASE("transient save files: the asset registry never registers, mints or writes for one", "[text-io]")
{
    const ScratchDir s("arcane-te2-transient-registry");
    const std::string real = R"({ "id": "cccc3333-3333-4333-8333-333333333333" })";
    WriteAll(s.dir / "mat.arcmat", real);
    WriteAll(s.dir / "mat.arcmat.arctmp~42-1", real);
    WriteAll(s.dir / "x.arctmp~42-2.json", R"({ "name": "no id yet" })");                       // would be minted + written back
    WriteAll(s.dir / "y.arctmp~42-4.json", R"({ "id": "dddd4444-4444-4444-8444-444444444444" })");  // would register
    WriteAll(s.dir / "hero.png", "notapng");
    WriteAll(s.dir / "hero.png.arctmp~42-3", "notapng");

    Arcane::AssetRegistry registry;
    CHECK(registry.ScanContent(s.dir, "game") == 2);   // mat.arcmat + hero.png only
    CHECK(ReadAll(s.dir / "x.arctmp~42-2.json") == R"({ "name": "no id yet" })");
    CHECK_FALSE(std::filesystem::exists(s.dir / "hero.png.arctmp~42-3.meta"));
    CHECK_FALSE(registry.AddFile(s.dir / "y.arctmp~42-4.json", s.dir, "game").has_value());
    CHECK_FALSE(Arcane::AssetRegistry::PeekId(s.dir / "y.arctmp~42-4.json").has_value());
    CHECK(Arcane::AssetRegistry::PeekId(s.dir / "mat.arcmat").has_value());
}

TEST_CASE("transient save files: mid-session content discovery skips them", "[text-io]")
{
    const ScratchDir s("arcane-te2-transient-discovery");
    WriteAll(s.dir / "hero.png", "notapng");
    WriteAll(s.dir / "hero.png.arctmp~5-1", "notapng");
    WriteAll(s.dir / "b.arctmp~5-2.png", "notapng");   // a .png by extension: only the rule keeps it out
    const auto found = Arcane::Editor::EnumerateContentSourceFiles(s.dir, Arcane::Editor::kDiscoveryExtensions);
    REQUIRE(found.size() == 1);
    CHECK(found[0].filename() == "hero.png");
}
