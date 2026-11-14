// Text editor TE2-20 (spec s5.3, s9): the real routes on a real DocumentHost --
// explicit text extensions (text routes, not dedicated factories), the sniffing
// fallback, binary refusal, C/C++ not claimed (until TE7-9, D15), one tab per
// file whatever the spelling, path:line:col parsing with a character column.
#include <catch2/catch_test_macros.hpp>

#include "Documents/DocumentHost.hpp"
#include "TextEditor/Document/TextDocument.hpp"
#include "TextEditor/Document/TextDocumentRoutes.hpp"

#include <algorithm>
#include <cwctype>
#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>

using namespace Arcane::Editor;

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
}

TEST_CASE("text routes: path[:line[:col]] parses, a drive letter is never a line", "[text-doc]")
{
    const PathAndPoint a = SplitPathAndPoint("C:/proj/notes.md:12:3");
    CHECK(a.path == std::filesystem::path("C:/proj/notes.md"));
    CHECK(a.point.row == 11u);
    CHECK(a.point.col == 2u);
    const PathAndPoint b = SplitPathAndPoint("Config/app.ini:7");
    CHECK(b.path == std::filesystem::path("Config/app.ini"));
    CHECK(b.point.row == 6u);
    CHECK(b.point.col == 0u);
    const PathAndPoint c = SplitPathAndPoint("C:/proj/notes.md");
    CHECK(c.path == std::filesystem::path("C:/proj/notes.md"));
    CHECK(c.point.row == 0u);
    CHECK(SplitPathAndPoint("C:").path == std::filesystem::path("C:"));
    CHECK(SplitPathAndPoint("a.md:0").point.row == 0u);       // line 0 clamps to the first row
    CHECK(SplitPathAndPoint("a.md:x").path == std::filesystem::path("a.md:x"));
    // R3-14: an over-long number never throws; it saturates and the row clamps later.
    const PathAndPoint huge = SplitPathAndPoint("a.md:99999999999999999999");
    CHECK(huge.path == std::filesystem::path("a.md"));
    CHECK(huge.point.row == 0xFFFFFFFEu);
    const PathAndPoint hugeCol = SplitPathAndPoint("notes.md:99999999999:99999999999");
    CHECK(hugeCol.path == std::filesystem::path("notes.md"));
    CHECK(hugeCol.point.col == 0xFFFFFFFEu);
}

TEST_CASE("text routes: a file:line:col column counts characters and is converted to bytes on the target row", "[text-doc]")
{
    const ScratchDir s("arcane-te2-routes-col");
    const std::string_view bytes = "x\ncaf\xC3\xA9 = 1\n";          // row 1: "caf\u00e9 = 1", the e-acute is two bytes
    WriteAll(s.dir / "menu.txt", bytes);
    const std::u8string u = (s.dir / "menu.txt").generic_u8string();
    const std::string spelled = std::string(reinterpret_cast<const char*>(u.data()), u.size()) + ":2:6";
    const PathAndPoint at = SplitPathAndPoint(spelled);
    CHECK(at.point.row == 1u);
    CHECK(at.point.col == 5u);                                         // 0-based CHARACTER column: the '='

    const Arcane::Text::Rope rope = Arcane::Text::Rope::FromUtf8(bytes);
    CHECK(CharColumnToByteColumn(rope, at.point).col == 6u);           // five characters are six bytes
    CHECK(CharColumnToByteColumn(rope, Arcane::Text::Point{ 1, 99 }).col == 9u);   // past the row: its byte length
    CHECK(CharColumnToByteColumn(rope, Arcane::Text::Point{ 9, 0 }).row == 2u);    // past the last row: the last row
    CHECK(CharColumnToByteColumn(rope, Arcane::Text::Point{ 0, 1 }).col == 1u);    // ASCII: characters == bytes

    DocumentHost host;
    RegisterTextDocumentRoutes(host, TextRouteServices{});
    auto* doc = dynamic_cast<TextDocument*>(OpenAtPathAndPoint(host, at));
    REQUIRE(doc != nullptr);
    CHECK(doc->Model().selections.Primary().head == 8u);              // row start 2 + 6 bytes: on the '=', not inside the e-acute
    CHECK(OpenAtPathAndPoint(host, PathAndPoint{ s.dir / "missing.txt", {} }) == nullptr);
}

TEST_CASE("text routes: text files open, binary is refused, C/C++ is not claimed, one tab per file", "[text-doc]")
{
    const ScratchDir s("arcane-te2-routes");
    WriteAll(s.dir / "README.md", "# hi\n");
    WriteAll(s.dir / "LICENSE", "plain text, no extension\n");
    WriteAll(s.dir / "blob.dat", std::string("\0\1\2", 3));
    WriteAll(s.dir / "crash.log", std::string("ok\0bad\n", 7));
    WriteAll(s.dir / "hero.png", "\x89PNG");
    WriteAll(s.dir / "Game.cpp", "int main() {}\n");

    DocumentHost host;
    RegisterTextDocumentRoutes(host, TextRouteServices{});

    auto* md = dynamic_cast<TextDocument*>(host.OpenPath(s.dir / "README.md"));
    REQUIRE(md != nullptr);
    CHECK(host.HasFactory(s.dir / "README.md"));
    CHECK_FALSE(host.HasDedicatedFactory(s.dir / "README.md"));         // registered through RegisterTextFactory (TE2-19)

#ifdef _WIN32   // R3-10: a case-insensitive volume is a Windows fact
    std::wstring upper = (s.dir / "README.md").wstring();
    std::transform(upper.begin(), upper.end(), upper.begin(), [](wchar_t c) { return static_cast<wchar_t>(std::towupper(c)); });
    CHECK(host.OpenPath(upper) == md);                                  // canonical identity: one tab
#endif
    CHECK(host.OpenPath(s.dir / "." / "README.md") == md);              // canonical identity on every platform
    CHECK(host.Count() == 1u);

    CHECK(dynamic_cast<TextDocument*>(host.OpenPath(s.dir / "LICENSE")) != nullptr);   // the fallback sniffs text
    CHECK(host.OpenPath(s.dir / "blob.dat") == nullptr);                 // the fallback sniffs binary: refused
    auto* log = dynamic_cast<TextDocument*>(host.OpenPath(s.dir / "crash.log"));      // .log is explicit: opens read-only
    REQUIRE(log != nullptr);
    CHECK(log->ReadOnlyReason() == TextReadOnlyReason::Binary);
    CHECK(host.OpenPath(s.dir / "hero.png") == nullptr);                 // a known binary format
    CHECK_FALSE(host.HasFactory(s.dir / "hero.png"));

    // The fallback refuses a C/C++ source until TE7-9 (D15) -- TE7-9 inverts these three checks.
    CHECK_FALSE(host.HasFactory(s.dir / "Game.cpp"));                    // so Problems keeps routing a C++ row to OpenAsText -> OpenSourceAtLine
    CHECK(host.OpenPath(s.dir / "Game.cpp") == nullptr);
    CHECK(host.OpenAt(s.dir / "Game.cpp", Arcane::Text::Point{ 9, 0 }) == nullptr);

    auto* atLine = dynamic_cast<TextDocument*>(host.OpenAt(s.dir / "README.md", Arcane::Text::Point{ 0, 2 }));
    REQUIRE(atLine == md);
    CHECK(md->Model().selections.Primary().head == 2u);
    CHECK(host.Count() == 3u);

    // The app's order: a dedicated editor first, then the text routes -- only the
    // dedicated one is a dedicated factory (TE6-12's lock, TE7-9's FileOpener).
    DocumentHost withEditor;
    withEditor.RegisterFactory(".arcmat", [](const std::filesystem::path&) -> std::unique_ptr<EditorDocument> { return nullptr; });
    RegisterTextDocumentRoutes(withEditor, TextRouteServices{});
    CHECK(withEditor.HasDedicatedFactory(s.dir / "Brick.arcmat"));
    CHECK(withEditor.HasFactory(s.dir / "notes.md"));
    CHECK_FALSE(withEditor.HasDedicatedFactory(s.dir / "notes.md"));
    CHECK_FALSE(withEditor.HasDedicatedFactory(s.dir / "LICENSE"));     // the fallback is not one either
}
