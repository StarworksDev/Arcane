#pragma once

// The text save's PURE half (text editor spec s5.3): which step a save takes,
// how a ReplaceFileW failure classifies, the `.arctmp~` temp/backup names and
// the self-save fingerprint. No <windows.h>: the Win32 error codes the save
// classifies are spelled here, and TextFileIO.cpp does the I/O.

#include <Arcane/Core/Constant.hpp>

#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace Arcane::Editor
{
    namespace Win32Error
    {
        ARC_CONSTANT("Win32 vocabulary: winerror.h codes the text save path classifies")
        inline constexpr std::uint32_t kSuccess = 0, kInvalidFunction = 1, kFileNotFound = 2, kPathNotFound = 3,
                                       kAccessDenied = 5, kSharingViolation = 32, kLockViolation = 33,
                                       kNotSupported = 50, kDiskFull = 112, kUnableToRemoveReplaced = 1175,
                                       kUnableToMoveReplacement = 1176, kUnableToMoveReplacement2 = 1177;
    }

    // FileStamp::attributes vocabulary. Windows stores the raw dwFileAttributes;
    // the POSIX StatFile (R3-10) sets only kReadOnly, when the owner cannot write.
    namespace FileAttributes
    {
        ARC_CONSTANT("Win32 vocabulary: FILE_ATTRIBUTE_READONLY (winnt.h), shared with the POSIX read-only stat")
        inline constexpr std::uint32_t kReadOnly = 0x1;
    }

    // One stat of a file. mtime is the raw FILETIME (100 ns ticks) on Windows and
    // std::filesystem::file_time_type ticks elsewhere -- only ever compared, never converted.
    struct FileStamp
    {
        bool          exists = false;
        std::uint64_t size = 0;
        std::int64_t  mtime = 0;
        std::uint32_t attributes = 0;
    };
    [[nodiscard]] bool SameStamp(const FileStamp& a, const FileStamp& b);

    // A process the Restart Manager says holds the file open.
    struct FileHolder
    {
        std::uint32_t pid = 0;
        std::string   appName;            // UTF-8, as the Restart Manager names it
        bool          thisProcess = false;
    };

    enum class SaveMode : std::uint8_t
    {
        Atomic,                    // the ordinary save: holders checked first
        AtomicSkipHolderCheck,     // "Save anyway": replace, detaching any writer
        OverwriteInPlace,          // truncate + rewrite through a write-shared handle (not atomic)
        RemoveReadOnlyThenAtomic,  // the confirmed "Remove read-only and save"
    };

    struct SaveFacts
    {
        bool targetExists = false;
        bool readOnlyAttribute = false;
        bool underFollow = false;            // the document follows the file (TE6 sets it)
        bool recentExternalWrite = false;    // written by someone else within editor.text.recentWriteSeconds
        std::vector<FileHolder> holders;     // the Restart Manager's answer (empty when not asked)
        SaveMode mode = SaveMode::Atomic;
    };

    enum class SaveStep : std::uint8_t
    {
        CreateNew,                 // temp + MoveFileExW(MOVEFILE_WRITE_THROUGH)
        ReplaceAtomic,             // temp + ReplaceFileW (MoveFileExW fallback where unsupported)
        OverwriteInPlace,
        ClearReadOnlyThenReplace,
        RefuseReadOnly,            // banner: Save As..., Remove read-only and save (confirmed)
        AskAboutHolders,           // banner: Overwrite in place / Save anyway / Cancel
    };
    [[nodiscard]] SaveStep PlanSave(const SaveFacts& facts);
    // The Restart Manager is asked only when its answer can change the step.
    [[nodiscard]] bool NeedsHolderCheck(bool targetExists, bool readOnlyAttribute, SaveMode mode);

    enum class ReplaceFailure : std::uint8_t
    {
        Unsupported,          // ERROR_INVALID_FUNCTION / ERROR_NOT_SUPPORTED: fall back to MoveFileExW
        OriginalIntact,       // _REPLACEMENT (1176) / REMOVE_REPLACED (1175, backup named): delete the temp
        OriginalUnderBackup,  // _REPLACEMENT_2 (1177): move the backup back first
        SharingViolation,
        AccessDenied,
        Other,
    };
    [[nodiscard]] ReplaceFailure ClassifyReplaceFailure(std::uint32_t win32Error);

    // `<target>.arctmp~<pid>-<serial>`, beside the target (same volume, so
    // ReplaceFileW and MoveFileExW never copy across volumes).
    [[nodiscard]] std::filesystem::path TransientSavePath(const std::filesystem::path& target,
                                                          std::uint32_t pid, std::uint32_t serial);
    [[nodiscard]] std::filesystem::path TransientBackupPath(const std::filesystem::path& temp);   // temp + ".bak"
    [[nodiscard]] std::uint32_t NextTransientSerial();   // process-wide, thread-safe, starts at 1

    // What a save wrote (spec s5.3 self-save suppression).
    struct FileFingerprint
    {
        std::uint64_t size = 0;
        std::int64_t  mtime = 0;
        std::uint64_t hash = 0;
        bool          valid = false;
    };
    [[nodiscard]] std::uint64_t HashBytes(std::string_view bytes);   // FNV-1a 64
    [[nodiscard]] FileFingerprint FingerprintOf(std::string_view bytes, std::int64_t mtime);
}
