// Text editor TE2-5/TE2-6 (spec s5.3), the platform-neutral half: what every
// platform's TextFileIO must do -- read whole and by range, refuse above the
// limit, stat (read-only included), name a missing file, canonicalise an
// existing path. The Win32-only behaviours are TextFileReadTest.cpp /
// TextFileSaveTest.cpp / TextFileHoldersTest.cpp.
#include <catch2/catch_test_macros.hpp>

#include "TextEditor/Document/TextFileIO.hpp"

#include <filesystem>
#include <fstream>
#include <optional>
#include <string>
#include <string_view>

using namespace Arcane::Editor;

namespace
{
    struct PortableScratch
    {
        std::filesystem::path dir;
        explicit PortableScratch(const char* name) : dir(std::filesystem::temp_directory_path() / name)
        {
            std::error_code ec;
            std::filesystem::remove_all(dir, ec);
            std::filesystem::create_directories(dir);
        }
        ~PortableScratch()
        {
            std::error_code ec;
            for (const auto& e : std::filesystem::recursive_directory_iterator(dir, ec))
                std::filesystem::permissions(e.path(), std::filesystem::perms::owner_write,
                                             std::filesystem::perm_options::add, ec);
            std::filesystem::remove_all(dir, ec);
        }
    };

    void Put(const std::filesystem::path& p, std::string_view bytes)
    {
        std::ofstream(p, std::ios::binary).write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    }
}

TEST_CASE("text file io (portable): read, range, limit, stat, missing, canonical", "[text-io]")
{
    const PortableScratch s("arcane-te2-portable-read");
    const std::filesystem::path p = s.dir / "notes.txt";
    Put(p, "0123456789");

    const ReadOutcome r = ReadFileShared(p, 1024);
    CHECK(r.ok);
    CHECK(r.bytes == "0123456789");
    CHECK(r.stamp.size == 10u);
    CHECK(ReadRangeShared(p, 4, 3) == std::optional<std::string>("456"));
    CHECK(ReadRangeShared(p, 8, 10) == std::optional<std::string>("89"));   // shorter when the file is
    const ReadOutcome big = ReadFileShared(p, 4);
    CHECK_FALSE(big.ok);
    CHECK(big.tooLarge);
    CHECK(big.stamp.size == 10u);

    const ReadOutcome missing = ReadFileShared(s.dir / "gone.txt", 1024);
    CHECK_FALSE(missing.ok);
    CHECK(missing.win32Error == Win32Error::kFileNotFound);
    CHECK_FALSE(StatFile(s.dir / "gone.txt").exists);
    CHECK_FALSE(CanonicalFilePath(s.dir / "gone.txt").has_value());

    // std::filesystem::permissions toggles FILE_ATTRIBUTE_READONLY on Windows and the mode bits elsewhere.
    std::filesystem::permissions(p, std::filesystem::perms::owner_write | std::filesystem::perms::group_write |
                                    std::filesystem::perms::others_write, std::filesystem::perm_options::remove);
    CHECK((StatFile(p).attributes & FileAttributes::kReadOnly) != 0);
    std::filesystem::permissions(p, std::filesystem::perms::owner_write, std::filesystem::perm_options::add);
    CHECK((StatFile(p).attributes & FileAttributes::kReadOnly) == 0);
    CHECK(StatFile(p).mtime != 0);
    CHECK(FileIndexOf(p) != 0u);

    const auto canon = CanonicalFilePath(p);
    REQUIRE(canon.has_value());
    CHECK(CanonicalFilePath(s.dir / "." / "notes.txt") == canon);
}
