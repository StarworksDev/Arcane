#include "TextEditor/Document/TextSavePlan.hpp"

#include <Arcane/IO/TransientFiles.hpp>

#include <atomic>
#include <string>

namespace Arcane::Editor
{
    bool SameStamp(const FileStamp& a, const FileStamp& b)
    {
        if (a.exists != b.exists) return false;
        if (!a.exists) return true;
        return a.size == b.size && a.mtime == b.mtime;
    }

    SaveStep PlanSave(const SaveFacts& f)
    {
        if (!f.targetExists)
            return SaveStep::CreateNew;
        if (f.readOnlyAttribute)
            return f.mode == SaveMode::RemoveReadOnlyThenAtomic ? SaveStep::ClearReadOnlyThenReplace
                                                                : SaveStep::RefuseReadOnly;
        if (f.mode == SaveMode::OverwriteInPlace)
            return SaveStep::OverwriteInPlace;
        if (f.mode == SaveMode::Atomic && (!f.holders.empty() || f.underFollow || f.recentExternalWrite))
            return SaveStep::AskAboutHolders;
        return SaveStep::ReplaceAtomic;
    }

    bool NeedsHolderCheck(bool targetExists, bool readOnlyAttribute, SaveMode mode)
    {
        return targetExists && !readOnlyAttribute && mode == SaveMode::Atomic;
    }

    ReplaceFailure ClassifyReplaceFailure(std::uint32_t e)
    {
        using namespace Win32Error;
        if (e == kInvalidFunction || e == kNotSupported)               return ReplaceFailure::Unsupported;
        if (e == kUnableToMoveReplacement || e == kUnableToRemoveReplaced) return ReplaceFailure::OriginalIntact;
        if (e == kUnableToMoveReplacement2)                            return ReplaceFailure::OriginalUnderBackup;
        if (e == kSharingViolation || e == kLockViolation)            return ReplaceFailure::SharingViolation;
        if (e == kAccessDenied)                                        return ReplaceFailure::AccessDenied;
        return ReplaceFailure::Other;
    }

    std::filesystem::path TransientSavePath(const std::filesystem::path& target, std::uint32_t pid, std::uint32_t serial)
    {
        std::filesystem::path p = target;
        p += std::string(Arcane::kTransientSaveMarker) + std::to_string(pid) + "-" + std::to_string(serial);
        return p;
    }

    std::filesystem::path TransientBackupPath(const std::filesystem::path& temp)
    {
        std::filesystem::path p = temp;
        p += ".bak";
        return p;
    }

    std::uint32_t NextTransientSerial()
    {
        static std::atomic<std::uint32_t> serial{ 0 };
        return serial.fetch_add(1, std::memory_order_relaxed) + 1;
    }

    std::uint64_t HashBytes(std::string_view bytes)
    {
        ARC_CONSTANT("algorithm: FNV-1a 64-bit offset basis and prime")
        constexpr std::uint64_t kBasis = 0xcbf29ce484222325ull, kPrime = 0x100000001b3ull;
        std::uint64_t h = kBasis;
        for (const char c : bytes)
        {
            h ^= static_cast<std::uint8_t>(c);
            h *= kPrime;
        }
        return h;
    }

    FileFingerprint FingerprintOf(std::string_view bytes, std::int64_t mtime)
    {
        return FileFingerprint{ bytes.size(), mtime, HashBytes(bytes), true };
    }
}
