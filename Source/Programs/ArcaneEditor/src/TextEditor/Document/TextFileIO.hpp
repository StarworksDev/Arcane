#pragma once

// TextFileIO (text editor spec s5.3): the Windows file layer under
// TextDocument. Reads open with FILE_SHARE_READ | FILE_SHARE_WRITE |
// FILE_SHARE_DELETE, so a running game (or the editor's own logger) keeps
// writing, rotating or deleting the file being viewed. Identity is the
// canonical path from GetFinalPathNameByHandleW (case, 8.3 names, junctions
// and symlinks resolved). Saves (TE2-6) and holder checks (TE2-7) live here too.

#include "TextEditor/Document/TextSavePlan.hpp"

#include <Arcane/Core/Constant.hpp>

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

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

    // ---- saving (spec s5.3) --------------------------------------------------

    // The Win32 calls a test must be able to fail on purpose. Each returns 0 on
    // success, else the GetLastError() value. PathChar is wchar_t on Windows (the
    // only platform that uses the seams); the portable save ignores them (R3-10).
    using PathChar = std::filesystem::path::value_type;
    struct SaveFileOps
    {
        std::uint32_t (*replaceFile)(const PathChar* replaced, const PathChar* replacement, const PathChar* backup) = nullptr;
        std::uint32_t (*moveFile)(const PathChar* from, const PathChar* to, std::uint32_t flags) = nullptr;
        std::vector<FileHolder> (*listHolders)(const std::filesystem::path& file) = nullptr;   // null = never asked
    };
    [[nodiscard]] const SaveFileOps& RealSaveFileOps();

    namespace MoveFlags
    {
        ARC_CONSTANT("Win32 vocabulary: MoveFileExW flags (winbase.h), spelled for the SaveFileOps seam")
        inline constexpr std::uint32_t kReplaceExisting = 0x1, kWriteThrough = 0x8;
    }

    enum class SaveStatus : std::uint8_t
    {
        Saved,
        SavedWithoutAclPreservation,  // ReplaceFileW unsupported here: MoveFileExW replaced it (noted once)
        ReadOnlyAttribute,            // refused (D14 banner)
        AccessDenied,                 // ACL: the same banner without the remove option
        SharingViolation,             // held without delete sharing: Retry / Save As / Overwrite in place
        HoldersPresent,               // writers would be orphaned: Overwrite in place / Save anyway / Cancel
        RecoveredOriginalIntact,      // _REPLACEMENT (or REMOVE_REPLACED): temp deleted, original untouched
        RecoveredFromBackup,          // _2: the backup was moved back to the original name
        RecoveryFailed,               // _2 and the move back failed: tempPath + backupPath both survive
        WriteFailed,                  // the temp could not be written (disk full, ...) or another failure
    };
    [[nodiscard]] constexpr bool SavedOk(SaveStatus s) noexcept
    {
        return s == SaveStatus::Saved || s == SaveStatus::SavedWithoutAclPreservation;
    }

    struct SaveRequest
    {
        std::filesystem::path target;
        std::string_view      bytes;
        SaveMode              mode = SaveMode::Atomic;
        bool                  underFollow = false;
        bool                  recentExternalWrite = false;
        std::uint32_t         pid = 0;   // the temp name's pid; 0 = this process
    };

    struct SaveOutcome
    {
        SaveStatus              status = SaveStatus::WriteFailed;
        std::uint32_t           win32Error = 0;
        std::vector<FileHolder> holders;                     // HoldersPresent
        bool                    overwriteInPlaceAvailable = false;
        std::filesystem::path   tempPath, backupPath;        // named for RecoveryFailed
        FileFingerprint         written;                     // valid when SavedOk
    };

    [[nodiscard]] SaveOutcome SaveFileBytes(const SaveRequest& request, const SaveFileOps& ops = RealSaveFileOps());
    // True when a GENERIC_WRITE open sharing all three ways succeeds: every current
    // holder allows write sharing, so "Overwrite in place" can be offered.
    [[nodiscard]] bool ProbeWriteShared(const std::filesystem::path& file);

    // The processes the Windows Restart Manager says hold `file` open (spec
    // s5.3: a replace would orphan a writer). Empty when none, or when the
    // Restart Manager cannot answer. This process is included and marked
    // (`thisProcess`); SaveFileBytes drops it before deciding (finding 2.7).
    [[nodiscard]] std::vector<FileHolder> ListFileHolders(const std::filesystem::path& file);
}
