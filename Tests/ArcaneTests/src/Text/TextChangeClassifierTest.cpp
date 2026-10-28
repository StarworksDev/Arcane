// Text editor TE2-4 (spec s3.5, s5.3): what a fresh stat of an open file means,
// and what the document does about it.
#include <catch2/catch_test_macros.hpp>

#include "TextEditor/Document/TextChangeClassifier.hpp"

#include <string>

using namespace Arcane::Editor;
using Arcane::Text::TextEncoding;

namespace
{
    SyncedFileState Synced(std::uint64_t size, std::int64_t mtime, std::string_view windowBytes)
    {
        SyncedFileState s;
        s.stamp = FileStamp{ true, size, mtime, 0 };
        s.windowHash = HashBytes(windowBytes);
        return s;
    }
}

TEST_CASE("disk change: the append window is the 4 KB before the old end", "[text-io]")
{
    CHECK(kAppendWindowBytes == 4096u);
    CHECK(AppendWindowStart(0) == 0u);
    CHECK(AppendWindowStart(100) == 0u);
    CHECK(AppendWindowStart(4096) == 0u);
    CHECK(AppendWindowStart(10000) == 10000u - 4096u);
}

TEST_CASE("disk change: classification", "[text-io]")
{
    const SyncedFileState s = Synced(10, 100, "0123456789");
    CHECK(ClassifyDiskChange(s, FileStamp{ true, 10, 100, 0 }, std::nullopt) == DiskChange::None);
    CHECK(ClassifyDiskChange(s, FileStamp{ false, 0, 0, 0 }, std::nullopt) == DiskChange::Deleted);
    CHECK(ClassifyDiskChange(s, FileStamp{ true, 4, 101, 0 }, std::nullopt) == DiskChange::Truncated);
    CHECK(ClassifyDiskChange(s, FileStamp{ true, 20, 101, 0 }, HashBytes("0123456789")) == DiskChange::Appended);
    CHECK(ClassifyDiskChange(s, FileStamp{ true, 20, 101, 0 }, HashBytes("XXXXXXXXXX")) == DiskChange::Rewritten);  // rotation
    CHECK(ClassifyDiskChange(s, FileStamp{ true, 20, 101, 0 }, std::nullopt) == DiskChange::Rewritten);             // window unreadable
    CHECK(ClassifyDiskChange(s, FileStamp{ true, 10, 105, 0 }, std::nullopt) == DiskChange::Rewritten);             // same size, new bytes

    SyncedFileState gone = s;
    gone.stamp = FileStamp{};
    CHECK(ClassifyDiskChange(gone, FileStamp{ false, 0, 0, 0 }, std::nullopt) == DiskChange::None);
    CHECK(ClassifyDiskChange(gone, FileStamp{ true, 3, 9, 0 }, std::nullopt) == DiskChange::Recreated);

    SyncedFileState saved = s;
    saved.selfSave = FileFingerprint{ 12, 200, 77, true };
    CHECK(ClassifyDiskChange(saved, FileStamp{ true, 12, 200, 0 }, std::nullopt) == DiskChange::SelfSave);

    SyncedFileState empty = Synced(0, 1, "");
    CHECK(ClassifyDiskChange(empty, FileStamp{ true, 5, 2, 0 }, HashBytes("")) == DiskChange::Appended);       // an empty log grows
}

TEST_CASE("disk change: append only when clean or read-only; everything else by the dirty rule", "[text-io]")
{
    CHECK(DecideDiskAction(DiskChange::None, false, false, false) == DiskAction::Ignore);
    CHECK(DecideDiskAction(DiskChange::SelfSave, true, false, false) == DiskAction::AcceptSelfSave);
    CHECK(DecideDiskAction(DiskChange::Appended, false, false, false) == DiskAction::AppendTail);
    CHECK(DecideDiskAction(DiskChange::Appended, false, true, false) == DiskAction::AppendTail);
    CHECK(DecideDiskAction(DiskChange::Appended, true, false, false) == DiskAction::DirtyBanner);   // dirty + growing = banner
    CHECK(DecideDiskAction(DiskChange::Appended, false, false, true) == DiskAction::SilentReload);  // tail completes a CRLF
    CHECK(DecideDiskAction(DiskChange::Appended, true, false, true) == DiskAction::DirtyBanner);
    CHECK(DecideDiskAction(DiskChange::Truncated, false, false, false) == DiskAction::SilentReload);
    CHECK(DecideDiskAction(DiskChange::Rewritten, true, false, false) == DiskAction::DirtyBanner);
    CHECK(DecideDiskAction(DiskChange::Recreated, false, false, false) == DiskAction::SilentReload);
    CHECK(DecideDiskAction(DiskChange::Deleted, false, false, false) == DiskAction::DeletedBanner);
    CHECK(DecideDiskAction(DiskChange::Deleted, true, false, false) == DiskAction::DeletedBanner);
}

TEST_CASE("disk change: a writer mid-character leaves the incomplete tail for the next poll", "[text-io]")
{
    CHECK(CompleteTailLength("abc", TextEncoding::Utf8) == 3u);
    CHECK(CompleteTailLength("ab\xC3", TextEncoding::Utf8) == 2u);              // lead of a 2-byte sequence, cut
    CHECK(CompleteTailLength("ab\xE2\x82", TextEncoding::Utf8) == 2u);          // 3-byte sequence, cut after 2
    CHECK(CompleteTailLength("ab\xE2\x82\xAC", TextEncoding::Utf8) == 5u);      // complete euro sign
    CHECK(CompleteTailLength("ab\x80", TextEncoding::Utf8) == 3u);              // a stray continuation is an invalid byte: complete
    CHECK(CompleteTailLength(std::string("a\0b", 3), TextEncoding::Utf16LE) == 2u);                   // odd byte held back
    CHECK(CompleteTailLength(std::string("\x3D\xD8", 2), TextEncoding::Utf16LE) == 0u);               // a lone high surrogate
    CHECK(CompleteTailLength(std::string("\xD8\x3D", 2), TextEncoding::Utf16BE) == 0u);
    CHECK(CompleteTailLength("\xE9\xE9", TextEncoding::Windows1252) == 2u);
    CHECK(CompleteTailLength("ab\xC3", TextEncoding::Utf8Bom) == 2u);           // Utf8Bom behaves as Utf8
    CHECK(CompleteTailLength("ab\xE2\x82\xAC", TextEncoding::Utf8Bom) == 5u);
}

TEST_CASE("disk change: a tail that turns a lone CR into CRLF reloads instead of appending", "[text-io]")
{
    CHECK(LastUnitOf("ab\r", TextEncoding::Utf8) == u'\r');
    CHECK(LastUnitOf(std::string("a\0\r\0", 4), TextEncoding::Utf16LE) == u'\r');
    CHECK(LastUnitOf(std::string("\0a\0\r", 4), TextEncoding::Utf16BE) == u'\r');
    CHECK(LastUnitOf("", TextEncoding::Utf8) == 0u);
    CHECK(TailSplitsCrLf(u'\r', "\nmore", TextEncoding::Utf8));
    CHECK_FALSE(TailSplitsCrLf(u'\n', "\nmore", TextEncoding::Utf8));
    CHECK_FALSE(TailSplitsCrLf(u'\r', "more", TextEncoding::Utf8));
    CHECK(TailSplitsCrLf(u'\r', std::string("\n\0", 2), TextEncoding::Utf16LE));
    CHECK(TailSplitsCrLf(u'\r', std::string("\0\n", 2), TextEncoding::Utf16BE));
    CHECK(TailSplitsCrLf(u'\r', "\n", TextEncoding::Windows1252));
    CHECK(LastUnitOf("ab\r", TextEncoding::Utf8Bom) == u'\r');                  // Utf8Bom behaves as Utf8
    CHECK(TailSplitsCrLf(u'\r', "\nmore", TextEncoding::Utf8Bom));
}
