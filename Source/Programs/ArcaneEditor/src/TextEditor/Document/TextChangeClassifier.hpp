#pragma once

// External-change classification (text editor spec s3.5, s5.3): what a fresh
// stat of an open text file means against what the document last synced, and
// what the document does about it. Pure; TextDocument::PollDisk feeds it.

#include <Arcane/Text/Core/FileCodec.hpp>
#include "TextEditor/Document/TextSavePlan.hpp"

#include <Arcane/Core/Constant.hpp>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>

namespace Arcane::Editor
{
    ARC_CONSTANT("spec s3.5: append detection hashes the 4 KB window just before the old end of the file")
    inline constexpr std::uint64_t kAppendWindowBytes = 4096;

    [[nodiscard]] std::uint64_t AppendWindowStart(std::uint64_t oldSize);

    // What the document knows about the bytes it holds.
    struct SyncedFileState
    {
        FileStamp       stamp;              // the stat the buffer equals
        std::uint64_t   windowHash = 0;     // HashBytes of [AppendWindowStart(size), size)
        std::uint16_t   lastUnit = 0;       // the file's last code unit (byte, or UTF-16 unit); 0 = empty
        FileFingerprint selfSave;           // what our last save wrote (spec s5.3 self-save suppression)
    };

    enum class DiskChange : std::uint8_t { None, SelfSave, Appended, Truncated, Rewritten, Deleted, Recreated };

    // `windowHashNow`: HashBytes of the file's bytes at [AppendWindowStart(synced
    // size), synced size) read NOW -- only meaningful when the file grew; nullopt
    // when it was not (or could not be) read, which classifies as Rewritten.
    [[nodiscard]] DiskChange ClassifyDiskChange(const SyncedFileState& synced, const FileStamp& now,
                                                std::optional<std::uint64_t> windowHashNow);

    enum class DiskAction : std::uint8_t { Ignore, AcceptSelfSave, AppendTail, SilentReload, DirtyBanner, DeletedBanner };
    // Append only when the document is clean or read-only (spec s3.5); a tail
    // that would turn the last lone CR into CRLF reloads instead.
    [[nodiscard]] DiskAction DecideDiskAction(DiskChange change, bool dirty, bool readOnly, bool tailSplitsCrLf);

    // The longest prefix of an appended tail that holds only whole characters.
    // Utf8Bom behaves as Utf8 in all three (the BOM sits at offset 0, never in a tail).
    [[nodiscard]] std::size_t CompleteTailLength(std::string_view tail, Text::TextEncoding encoding);
    [[nodiscard]] std::uint16_t LastUnitOf(std::string_view bytes, Text::TextEncoding encoding);
    [[nodiscard]] bool TailSplitsCrLf(std::uint16_t lastUnit, std::string_view tail, Text::TextEncoding encoding);
}
