#pragma once

// TextFileIO (text editor spec s5.3): the Windows file layer under
// TextDocument. Reads open with FILE_SHARE_READ | FILE_SHARE_WRITE |
// FILE_SHARE_DELETE, so a running game (or the editor's own logger) keeps
// writing, rotating or deleting the file being viewed. Identity is the
// canonical path from GetFinalPathNameByHandleW (case, 8.3 names, junctions
// and symlinks resolved). Saves (TE2-6) and holder checks (TE2-7) live here too.

#include "TextEditor/Document/TextSavePlan.hpp"

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>

namespace Arcane::Editor
{
    struct ReadOutcome
    {
        bool          ok = false;
        bool          tooLarge = false;   // above maxBytes: nothing read (the stamp is still filled)
        std::uint32_t win32Error = 0;
        std::string   bytes;
        FileStamp     stamp;              // on success stamp.size == bytes.size()
    };

    [[nodiscard]] ReadOutcome ReadFileShared(const std::filesystem::path& path, std::uint64_t maxBytes);
    // [offset, offset + length), shorter when the file is shorter; nullopt when it cannot be opened.
    [[nodiscard]] std::optional<std::string> ReadRangeShared(const std::filesystem::path& path,
                                                             std::uint64_t offset, std::uint64_t length);
    [[nodiscard]] FileStamp StatFile(const std::filesystem::path& path);
    // GetFinalPathNameByHandleW(FILE_NAME_NORMALIZED | VOLUME_NAME_DOS) with the
    // \\?\ (and \\?\UNC\) prefix stripped; nullopt when the file cannot be opened.
    // Known limit (spec s5.3): two hard links to one file stay two keys.
    [[nodiscard]] std::optional<std::filesystem::path> CanonicalFilePath(const std::filesystem::path& path);
    // nFileIndexHigh:Low, 0 when unreadable (ReplaceFileW changes it; overwrite in place does not).
    [[nodiscard]] std::uint64_t FileIndexOf(const std::filesystem::path& path);
}
