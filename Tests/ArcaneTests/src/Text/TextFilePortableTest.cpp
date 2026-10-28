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
            std::filesystem::recursive_directory_iterator it(dir, ec);
            for (; !ec && it != std::filesystem::recursive_directory_iterator(); it.increment(ec))
            {
                std::error_code permEc;
                std::filesystem::permissions(it->path(), std::filesystem::perms::owner_write,
                                             std::filesystem::perm_options::add, permEc);
            }
            ec.clear();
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
    CHECK(ReadRangeShared(p, 4, ~std::uint64_t{ 0 }) == std::optional<std::string>("456789"));   // a huge length never allocates
    CHECK(ReadRangeShared(p, 99, 5) == std::optional<std::string>(""));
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

TEST_CASE("text save (portable): create, replace, read-only refused, confirmed removal, in place", "[text-io]")
{
    const PortableScratch s("arcane-te2-portable-save");
    const std::filesystem::path p = s.dir / "notes.md";

    const SaveOutcome created = SaveFileBytes({ p, "first\n" });
    CHECK(created.status == SaveStatus::Saved);
    CHECK(ReadFileShared(p, 1024).bytes == "first\n");
    CHECK(created.written.valid);
    CHECK(created.written.hash == HashBytes("first\n"));
    CHECK(SameStamp(FileStamp{ true, created.written.size, created.written.mtime, 0 }, StatFile(p)));

    // A replace keeps the permission bits (POSIX modes are meaningless on Windows).
#ifndef _WIN32
    std::filesystem::permissions(p, std::filesystem::perms::owner_read | std::filesystem::perms::owner_write |
                                    std::filesystem::perms::owner_exec, std::filesystem::perm_options::replace);
#endif
    const SaveOutcome replaced = SaveFileBytes({ p, "second\n" });
    CHECK(replaced.status == SaveStatus::Saved);
    CHECK(ReadFileShared(p, 1024).bytes == "second\n");
    CHECK(SameStamp(FileStamp{ true, replaced.written.size, replaced.written.mtime, 0 }, StatFile(p)));
#ifndef _WIN32
    CHECK(std::filesystem::status(p).permissions() == (std::filesystem::perms::owner_read |
                                                       std::filesystem::perms::owner_write |
                                                       std::filesystem::perms::owner_exec));
#endif

    std::filesystem::permissions(p, std::filesystem::perms::owner_write | std::filesystem::perms::group_write |
                                    std::filesystem::perms::others_write, std::filesystem::perm_options::remove);
    CHECK(SaveFileBytes({ p, "mine\n" }).status == SaveStatus::ReadOnlyAttribute);
    CHECK(ReadFileShared(p, 1024).bytes == "second\n");
    CHECK(SaveFileBytes({ p, "mine\n", SaveMode::RemoveReadOnlyThenAtomic }).status == SaveStatus::Saved);
    CHECK(ReadFileShared(p, 1024).bytes == "mine\n");

    const SaveOutcome inPlace = SaveFileBytes({ p, "in place\n", SaveMode::OverwriteInPlace });
    CHECK(inPlace.status == SaveStatus::Saved);
    CHECK(SameStamp(FileStamp{ true, inPlace.written.size, inPlace.written.mtime, 0 }, StatFile(p)));
    CHECK(ReadFileShared(p, 1024).bytes == "in place\n");
    for (const auto& e : std::filesystem::directory_iterator(s.dir))
        CHECK(e.path().filename() == "notes.md");   // no temp left behind
}
