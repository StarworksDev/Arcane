// Text editor TE2-3 (spec s5.3): the save's pure decisions -- which step a save
// takes, how a ReplaceFileW failure classifies, the temp/backup names, and the
// self-save fingerprint's hash.
#include <catch2/catch_test_macros.hpp>

#include "TextEditor/Document/TextSavePlan.hpp"

#include <Arcane/IO/TransientFiles.hpp>

using namespace Arcane::Editor;

TEST_CASE("save plan: the step a save takes", "[text-io]")
{
    SaveFacts f;
    f.targetExists = false;
    CHECK(PlanSave(f) == SaveStep::CreateNew);                        // a new file: temp + MoveFileExW

    f.targetExists = true;
    CHECK(PlanSave(f) == SaveStep::ReplaceAtomic);                    // the ordinary save

    f.readOnlyAttribute = true;
    CHECK(PlanSave(f) == SaveStep::RefuseReadOnly);                   // D14: refused with the banner
    f.mode = SaveMode::OverwriteInPlace;
    CHECK(PlanSave(f) == SaveStep::RefuseReadOnly);                   // no mode writes through the attribute...
    f.mode = SaveMode::RemoveReadOnlyThenAtomic;
    CHECK(PlanSave(f) == SaveStep::ClearReadOnlyThenReplace);         // ...except the confirmed removal
    f.readOnlyAttribute = false;
    f.mode = SaveMode::Atomic;

    f.holders.push_back({ 4242, "game.exe", false });
    CHECK(PlanSave(f) == SaveStep::AskAboutHolders);                  // a writer would be orphaned
    f.mode = SaveMode::AtomicSkipHolderCheck;
    CHECK(PlanSave(f) == SaveStep::ReplaceAtomic);                    // "Save anyway"
    f.mode = SaveMode::OverwriteInPlace;
    CHECK(PlanSave(f) == SaveStep::OverwriteInPlace);                 // "Overwrite in place"
    f.mode = SaveMode::Atomic;
    f.holders.clear();

    f.underFollow = true;
    CHECK(PlanSave(f) == SaveStep::AskAboutHolders);                  // always for a followed file
    f.underFollow = false;
    f.recentExternalWrite = true;
    CHECK(PlanSave(f) == SaveStep::AskAboutHolders);                  // ...and one written in the last recentWriteSeconds
}

TEST_CASE("save plan: the holder check runs only for an atomic replace of a writable existing file", "[text-io]")
{
    CHECK(NeedsHolderCheck(true, false, SaveMode::Atomic));
    CHECK_FALSE(NeedsHolderCheck(false, false, SaveMode::Atomic));
    CHECK_FALSE(NeedsHolderCheck(true, true, SaveMode::Atomic));
    CHECK_FALSE(NeedsHolderCheck(true, false, SaveMode::AtomicSkipHolderCheck));
    CHECK_FALSE(NeedsHolderCheck(true, false, SaveMode::OverwriteInPlace));
    CHECK_FALSE(NeedsHolderCheck(true, false, SaveMode::RemoveReadOnlyThenAtomic));
}

TEST_CASE("save plan: ReplaceFileW failures classify into the recovery the save runs", "[text-io]")
{
    CHECK(ClassifyReplaceFailure(Win32Error::kInvalidFunction) == ReplaceFailure::Unsupported);
    CHECK(ClassifyReplaceFailure(Win32Error::kNotSupported) == ReplaceFailure::Unsupported);
    CHECK(ClassifyReplaceFailure(Win32Error::kUnableToMoveReplacement) == ReplaceFailure::OriginalIntact);
    CHECK(ClassifyReplaceFailure(Win32Error::kUnableToRemoveReplaced) == ReplaceFailure::OriginalIntact);
    CHECK(ClassifyReplaceFailure(Win32Error::kUnableToMoveReplacement2) == ReplaceFailure::OriginalUnderBackup);
    CHECK(ClassifyReplaceFailure(Win32Error::kSharingViolation) == ReplaceFailure::SharingViolation);
    CHECK(ClassifyReplaceFailure(Win32Error::kLockViolation) == ReplaceFailure::SharingViolation);
    CHECK(ClassifyReplaceFailure(Win32Error::kAccessDenied) == ReplaceFailure::AccessDenied);
    CHECK(ClassifyReplaceFailure(Win32Error::kDiskFull) == ReplaceFailure::Other);
    CHECK(Win32Error::kUnableToRemoveReplaced == 1175u);
    CHECK(Win32Error::kUnableToMoveReplacement == 1176u);
    CHECK(Win32Error::kUnableToMoveReplacement2 == 1177u);
}

TEST_CASE("save plan: temp and backup live beside the target and match the .arctmp~ rule", "[text-io]")
{
    const std::filesystem::path target = "C:/proj/Config/notes.md";
    const std::filesystem::path temp = TransientSavePath(target, 1234, 7);
    CHECK(temp == std::filesystem::path("C:/proj/Config/notes.md.arctmp~1234-7"));
    CHECK(temp.parent_path() == target.parent_path());
    CHECK(Arcane::IsTransientSaveFile(temp));
    const std::filesystem::path backup = TransientBackupPath(temp);
    CHECK(backup == std::filesystem::path("C:/proj/Config/notes.md.arctmp~1234-7.bak"));
    CHECK(Arcane::IsTransientSaveFile(backup));
    const std::uint32_t a = NextTransientSerial();
    const std::uint32_t b = NextTransientSerial();
    CHECK(b == a + 1);
}

TEST_CASE("save plan: the fingerprint hash is FNV-1a 64 and stamps compare field by field", "[text-io]")
{
    CHECK(HashBytes("") == 0xcbf29ce484222325ull);         // the FNV-1a 64 test vectors
    CHECK(HashBytes("a") == 0xaf63dc4c8601ec8cull);
    CHECK(HashBytes("foobar") == 0x85944171f73967e8ull);
    const FileFingerprint fp = FingerprintOf("foobar", 99);
    CHECK(fp.valid);
    CHECK(fp.size == 6u);
    CHECK(fp.mtime == 99);
    CHECK(fp.hash == 0x85944171f73967e8ull);
    FileStamp s1{ true, 6, 99, 0 }, s2 = s1;
    CHECK(SameStamp(s1, s2));
    s2.mtime = 100;
    CHECK_FALSE(SameStamp(s1, s2));
    CHECK(SameStamp(FileStamp{}, FileStamp{}));            // both missing
}
