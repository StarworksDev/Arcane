#include "TextEditor/Document/TextFileIO.hpp"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <RestartManager.h>
#pragma comment(lib, "rstrtmgr.lib")   // RmStartSession / RmRegisterResources / RmGetList / RmEndSession

#include <algorithm>
#include <string_view>

namespace Arcane::Editor
{
    namespace
    {
        // Every text-editor open shares all three ways (spec s5.3).
        constexpr DWORD kShareAll = FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE;

        std::string WideToUtf8(const wchar_t* s)
        {
            const int n = ::WideCharToMultiByte(CP_UTF8, 0, s, -1, nullptr, 0, nullptr, nullptr);
            if (n <= 1)
                return {};
            std::string out(static_cast<std::size_t>(n - 1), '\0');
            ::WideCharToMultiByte(CP_UTF8, 0, s, -1, out.data(), n, nullptr, nullptr);
            return out;
        }

        struct Handle
        {
            HANDLE h = INVALID_HANDLE_VALUE;
            explicit Handle(HANDLE v) : h(v) {}
            ~Handle() { if (h != INVALID_HANDLE_VALUE) ::CloseHandle(h); }
            Handle(const Handle&) = delete;
            Handle& operator=(const Handle&) = delete;
            [[nodiscard]] bool Valid() const { return h != INVALID_HANDLE_VALUE; }
        };

        std::int64_t ToInt64(const FILETIME& ft)
        {
            return static_cast<std::int64_t>((static_cast<std::uint64_t>(ft.dwHighDateTime) << 32) | ft.dwLowDateTime);
        }

        std::uint64_t ToUInt64(DWORD high, DWORD low)
        {
            return (static_cast<std::uint64_t>(high) << 32) | low;
        }

        // Reads up to `length` bytes from the handle's position; a file that
        // shrank mid-read returns what was there.
        bool ReadUpTo(HANDLE h, std::uint64_t length, std::string& out)
        {
            out.resize(static_cast<std::size_t>(length));
            std::uint64_t done = 0;
            while (done < length)
            {
                const DWORD chunk = static_cast<DWORD>(std::min<std::uint64_t>(length - done, std::uint64_t{ 1 } << 30));
                DWORD got = 0;
                if (!::ReadFile(h, out.data() + done, chunk, &got, nullptr))
                    return false;
                if (got == 0)
                    break;
                done += got;
            }
            out.resize(static_cast<std::size_t>(done));
            return true;
        }

        // Writes everything; does not flush (callers flush once at the end).
        bool WriteAllHandle(HANDLE h, std::string_view bytes, DWORD& error)
        {
            std::size_t done = 0;
            while (done < bytes.size())
            {
                const DWORD chunk = static_cast<DWORD>(std::min<std::size_t>(bytes.size() - done, std::size_t{ 1 } << 30));
                DWORD wrote = 0;
                if (!::WriteFile(h, bytes.data() + done, chunk, &wrote, nullptr))
                {
                    error = ::GetLastError();
                    return false;
                }
                done += wrote;
            }
            return true;
        }

        // The temp beside the target. CREATE_NEW: a stale temp is never reused.
        std::uint32_t WriteTemp(const std::filesystem::path& temp, std::string_view bytes)
        {
            DWORD error = 0;
            bool ok = false;
            {
                const Handle h(::CreateFileW(temp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr));
                if (!h.Valid())
                    return ::GetLastError();
                ok = WriteAllHandle(h.h, bytes, error) && ::FlushFileBuffers(h.h);
                if (!ok && error == 0)
                    error = ::GetLastError();
            }
            if (!ok)
            {
                ::DeleteFileW(temp.c_str());
                return error != 0 ? error : Win32Error::kDiskFull;
            }
            return Win32Error::kSuccess;
        }

        SaveStatus StatusForError(std::uint32_t e)
        {
            if (e == Win32Error::kSharingViolation || e == Win32Error::kLockViolation) return SaveStatus::SharingViolation;
            if (e == Win32Error::kAccessDenied) return SaveStatus::AccessDenied;
            return SaveStatus::WriteFailed;
        }

        // A DELETE open that fails with a sharing violation: someone holds the
        // target without FILE_SHARE_DELETE, whatever code ReplaceFileW reported.
        bool HeldWithoutDeleteShare(const std::filesystem::path& target)
        {
            HANDLE h = ::CreateFileW(target.c_str(), DELETE, kShareAll, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
            if (h == INVALID_HANDLE_VALUE)
                return ::GetLastError() == ERROR_SHARING_VIOLATION;
            ::CloseHandle(h);
            return false;
        }

        std::uint32_t RealReplace(const wchar_t* replaced, const wchar_t* replacement, const wchar_t* backup)
        {
            return ::ReplaceFileW(replaced, replacement, backup, 0, nullptr, nullptr) ? 0u : ::GetLastError();
        }

        std::uint32_t RealMove(const wchar_t* from, const wchar_t* to, std::uint32_t flags)
        {
            return ::MoveFileExW(from, to, flags) ? 0u : ::GetLastError();
        }

        // Finding 2.5: a confirmed "Remove read-only and save" that did not save puts
        // the flag back on whichever name holds the original now -- the target, or,
        // after a _2 failure whose move back failed too, the backup.
        void RestoreAttributes(const std::filesystem::path& target, const std::filesystem::path& backup, DWORD attributes)
        {
            if (::GetFileAttributesW(target.c_str()) != INVALID_FILE_ATTRIBUTES)
                ::SetFileAttributesW(target.c_str(), attributes);
            else if (!backup.empty() && ::GetFileAttributesW(backup.c_str()) != INVALID_FILE_ATTRIBUTES)
                ::SetFileAttributesW(backup.c_str(), attributes);
        }

        SaveOutcome WriteInPlace(const std::filesystem::path& target, std::string_view bytes)
        {
            SaveOutcome out;
            const Handle h(::CreateFileW(target.c_str(), GENERIC_WRITE, kShareAll, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr));
            if (!h.Valid())
            {
                out.win32Error = ::GetLastError();
                out.status = StatusForError(out.win32Error);
                return out;
            }
            LARGE_INTEGER zero{};
            DWORD error = 0;
            if (!::SetFilePointerEx(h.h, zero, nullptr, FILE_BEGIN) || !WriteAllHandle(h.h, bytes, error)
                || !::SetEndOfFile(h.h) || !::FlushFileBuffers(h.h))
            {
                out.win32Error = error != 0 ? error : ::GetLastError();
                out.status = SaveStatus::WriteFailed;
                return out;
            }
            out.status = SaveStatus::Saved;
            return out;
        }
    }

    ReadOutcome ReadFileShared(const std::filesystem::path& path, std::uint64_t maxBytes)
    {
        ReadOutcome r;
        const Handle h(::CreateFileW(path.c_str(), GENERIC_READ, kShareAll, nullptr, OPEN_EXISTING,
                                     FILE_ATTRIBUTE_NORMAL | FILE_FLAG_SEQUENTIAL_SCAN, nullptr));
        if (!h.Valid())
        {
            r.win32Error = ::GetLastError();
            return r;
        }
        BY_HANDLE_FILE_INFORMATION info{};
        if (!::GetFileInformationByHandle(h.h, &info))
        {
            r.win32Error = ::GetLastError();
            return r;
        }
        const std::uint64_t size = ToUInt64(info.nFileSizeHigh, info.nFileSizeLow);
        r.stamp = FileStamp{ true, size, ToInt64(info.ftLastWriteTime), info.dwFileAttributes };
        if (size > maxBytes)
        {
            r.tooLarge = true;
            return r;
        }
        if (!ReadUpTo(h.h, size, r.bytes))
        {
            r.win32Error = ::GetLastError();
            r.bytes.clear();
            return r;
        }
        r.stamp.size = r.bytes.size();
        r.ok = true;
        return r;
    }

    std::optional<std::string> ReadRangeShared(const std::filesystem::path& path, std::uint64_t offset, std::uint64_t length)
    {
        const Handle h(::CreateFileW(path.c_str(), GENERIC_READ, kShareAll, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr));
        if (!h.Valid())
            return std::nullopt;
        LARGE_INTEGER total{};
        if (!::GetFileSizeEx(h.h, &total))
            return std::nullopt;
        const std::uint64_t fileSize = static_cast<std::uint64_t>(total.QuadPart);
        length = offset >= fileSize ? 0 : std::min<std::uint64_t>(length, fileSize - offset);   // never allocate past the file
        LARGE_INTEGER at{};
        at.QuadPart = static_cast<LONGLONG>(offset);
        if (!::SetFilePointerEx(h.h, at, nullptr, FILE_BEGIN))
            return std::nullopt;
        std::string out;
        if (!ReadUpTo(h.h, length, out))
            return std::nullopt;
        return out;
    }

    FileStamp StatFile(const std::filesystem::path& path)
    {
        WIN32_FILE_ATTRIBUTE_DATA data{};
        if (!::GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &data))
            return FileStamp{};
        return FileStamp{ true, ToUInt64(data.nFileSizeHigh, data.nFileSizeLow), ToInt64(data.ftLastWriteTime),
                          data.dwFileAttributes };
    }

    std::optional<std::filesystem::path> CanonicalFilePath(const std::filesystem::path& path)
    {
        const Handle h(::CreateFileW(path.c_str(), FILE_READ_ATTRIBUTES, kShareAll, nullptr, OPEN_EXISTING,
                                     FILE_FLAG_BACKUP_SEMANTICS, nullptr));
        if (!h.Valid())
            return std::nullopt;
        std::wstring buf(MAX_PATH, L'\0');
        DWORD n = ::GetFinalPathNameByHandleW(h.h, buf.data(), static_cast<DWORD>(buf.size()),
                                              FILE_NAME_NORMALIZED | VOLUME_NAME_DOS);
        if (n == 0)
            return std::nullopt;
        if (n >= buf.size())   // too small: n is the size needed, terminator included
        {
            buf.assign(n, L'\0');
            n = ::GetFinalPathNameByHandleW(h.h, buf.data(), static_cast<DWORD>(buf.size()),
                                            FILE_NAME_NORMALIZED | VOLUME_NAME_DOS);
            if (n == 0 || n >= buf.size())
                return std::nullopt;
        }
        buf.resize(n);
        constexpr std::wstring_view kUncPrefix = L"\\\\?\\UNC\\";
        constexpr std::wstring_view kLocalPrefix = L"\\\\?\\";
        if (std::wstring_view(buf).starts_with(kUncPrefix))
            return std::filesystem::path(L"\\\\" + buf.substr(kUncPrefix.size()));
        if (std::wstring_view(buf).starts_with(kLocalPrefix))
            return std::filesystem::path(buf.substr(kLocalPrefix.size()));
        return std::filesystem::path(buf);
    }

    std::uint64_t FileIndexOf(const std::filesystem::path& path)
    {
        const Handle h(::CreateFileW(path.c_str(), FILE_READ_ATTRIBUTES, kShareAll, nullptr, OPEN_EXISTING,
                                     FILE_FLAG_BACKUP_SEMANTICS, nullptr));
        BY_HANDLE_FILE_INFORMATION info{};
        if (!h.Valid() || !::GetFileInformationByHandle(h.h, &info))
            return 0;
        return ToUInt64(info.nFileIndexHigh, info.nFileIndexLow);
    }

    std::vector<FileHolder> ListFileHolders(const std::filesystem::path& file)
    {
        std::vector<FileHolder> out;
        DWORD session = 0;
        WCHAR key[CCH_RM_SESSION_KEY + 1] = {};
        if (::RmStartSession(&session, 0, key) != ERROR_SUCCESS)
            return out;
        const std::wstring path = file.wstring();
        LPCWSTR files[] = { path.c_str() };
        if (::RmRegisterResources(session, 1, files, 0, nullptr, 0, nullptr) == ERROR_SUCCESS)
        {
            UINT needed = 0;
            UINT count = 0;
            DWORD reasons = 0;
            std::vector<RM_PROCESS_INFO> infos;
            DWORD rc = ::RmGetList(session, &needed, &count, nullptr, &reasons);
            while (rc == ERROR_MORE_DATA)   // the list can grow between calls: ask again with the new size
            {
                infos.resize(needed);
                count = needed;
                rc = ::RmGetList(session, &needed, &count, infos.data(), &reasons);
            }
            if (rc == ERROR_SUCCESS)
                for (UINT i = 0; i < count; ++i)
                {
                    const DWORD pid = infos[i].Process.dwProcessId;
                    out.push_back(FileHolder{ static_cast<std::uint32_t>(pid), WideToUtf8(infos[i].strAppName),
                                              pid == ::GetCurrentProcessId() });
                }
        }
        ::RmEndSession(session);
        return out;
    }

    const SaveFileOps& RealSaveFileOps()
    {
        static const SaveFileOps ops{ &RealReplace, &RealMove, &ListFileHolders };
        return ops;
    }

    bool ProbeWriteShared(const std::filesystem::path& file)
    {
        const Handle h(::CreateFileW(file.c_str(), GENERIC_WRITE, kShareAll, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr));
        return h.Valid();
    }

    SaveOutcome SaveFileBytes(const SaveRequest& req, const SaveFileOps& ops)
    {
        SaveOutcome out;
        const FileStamp before = StatFile(req.target);
        bool clearedReadOnly = false;   // ClearReadOnlyThenReplace took the flag off
        const auto finish = [&](SaveStatus status) -> SaveOutcome
        {
            out.status = status;
            if (SavedOk(status))
                out.written = FingerprintOf(req.bytes, StatFile(req.target).mtime);
            else if (clearedReadOnly)
                RestoreAttributes(req.target, out.backupPath, before.attributes);   // finding 2.5: every non-success outcome
            return out;
        };

        SaveFacts facts;
        facts.targetExists = before.exists;
        facts.readOnlyAttribute = before.exists && (before.attributes & FILE_ATTRIBUTE_READONLY) != 0;
        facts.underFollow = req.underFollow;
        facts.recentExternalWrite = req.recentExternalWrite;
        facts.mode = req.mode;
        if (ops.listHolders && NeedsHolderCheck(facts.targetExists, facts.readOnlyAttribute, req.mode))
        {
            facts.holders = ops.listHolders(req.target);
            // Finding 2.7: this editor's own handles are never a writer the replace would
            // orphan. A followed or recently written file still asks (PlanSave's other two
            // reasons) -- which covers the editor opening its own log.
            std::erase_if(facts.holders, [](const FileHolder& h) { return h.thisProcess; });
        }

        switch (PlanSave(facts))
        {
        case SaveStep::RefuseReadOnly:
            return finish(SaveStatus::ReadOnlyAttribute);
        case SaveStep::AskAboutHolders:
            out.holders = std::move(facts.holders);
            out.overwriteInPlaceAvailable = ProbeWriteShared(req.target);
            return finish(SaveStatus::HoldersPresent);
        case SaveStep::OverwriteInPlace:
        {
            const SaveOutcome inPlace = WriteInPlace(req.target, req.bytes);
            out.win32Error = inPlace.win32Error;
            return finish(inPlace.status);
        }
        case SaveStep::ClearReadOnlyThenReplace:
            if (!::SetFileAttributesW(req.target.c_str(), before.attributes & ~static_cast<DWORD>(FILE_ATTRIBUTE_READONLY)))
            {
                out.win32Error = ::GetLastError();
                return finish(SaveStatus::AccessDenied);
            }
            clearedReadOnly = true;   // from here, a failure restores it (finish)
            break;   // then the atomic replace below
        case SaveStep::CreateNew:
        case SaveStep::ReplaceAtomic:
            break;
        }

        const std::uint32_t pid = req.pid != 0 ? req.pid : static_cast<std::uint32_t>(::GetCurrentProcessId());
        out.tempPath = TransientSavePath(req.target, pid, NextTransientSerial());
        if (const std::uint32_t e = WriteTemp(out.tempPath, req.bytes); e != Win32Error::kSuccess)
        {
            out.win32Error = e;
            return finish(e == Win32Error::kAccessDenied ? SaveStatus::AccessDenied : SaveStatus::WriteFailed);
        }

        if (!facts.targetExists)
        {
            if (const std::uint32_t e = ops.moveFile(out.tempPath.c_str(), req.target.c_str(), MoveFlags::kWriteThrough); e != 0)
            {
                ::DeleteFileW(out.tempPath.c_str());
                out.win32Error = e;
                return finish(e == Win32Error::kAccessDenied ? SaveStatus::AccessDenied : SaveStatus::WriteFailed);
            }
            return finish(SaveStatus::Saved);
        }

        out.backupPath = TransientBackupPath(out.tempPath);
        const std::uint32_t e = ops.replaceFile(req.target.c_str(), out.tempPath.c_str(), out.backupPath.c_str());
        if (e == Win32Error::kSuccess)
        {
            ::DeleteFileW(out.backupPath.c_str());   // a failed delete leaves an ignored .arctmp~ file
            return finish(SaveStatus::Saved);
        }
        out.win32Error = e;
        switch (ClassifyReplaceFailure(e))
        {
        case ReplaceFailure::Unsupported:
            if (const std::uint32_t m = ops.moveFile(out.tempPath.c_str(), req.target.c_str(),
                                                     MoveFlags::kReplaceExisting | MoveFlags::kWriteThrough); m == 0)
                return finish(SaveStatus::SavedWithoutAclPreservation);
            else
            {
                ::DeleteFileW(out.tempPath.c_str());
                out.win32Error = m;
                return finish(SaveStatus::WriteFailed);
            }
        case ReplaceFailure::OriginalUnderBackup:
            if (ops.moveFile(out.backupPath.c_str(), req.target.c_str(), MoveFlags::kWriteThrough) == 0)
            {
                ::DeleteFileW(out.tempPath.c_str());
                return finish(SaveStatus::RecoveredFromBackup);
            }
            return finish(SaveStatus::RecoveryFailed);
        case ReplaceFailure::SharingViolation:
            ::DeleteFileW(out.tempPath.c_str());
            out.overwriteInPlaceAvailable = ProbeWriteShared(req.target);
            return finish(SaveStatus::SharingViolation);
        case ReplaceFailure::OriginalIntact:
        case ReplaceFailure::AccessDenied:
            ::DeleteFileW(out.tempPath.c_str());
            if (HeldWithoutDeleteShare(req.target))
            {
                out.overwriteInPlaceAvailable = ProbeWriteShared(req.target);
                return finish(SaveStatus::SharingViolation);
            }
            return finish(ClassifyReplaceFailure(e) == ReplaceFailure::AccessDenied ? SaveStatus::AccessDenied
                                                                                   : SaveStatus::RecoveredOriginalIntact);
        case ReplaceFailure::Other:
            ::DeleteFileW(out.tempPath.c_str());
            return finish(SaveStatus::WriteFailed);
        }
        ::DeleteFileW(out.tempPath.c_str());
        return finish(SaveStatus::WriteFailed);
    }
}
#else   // !_WIN32 (R3-10): the portable path. A POSIX open never excludes a writer, so
        // there is no share mode to ask for; identity is std::filesystem::canonical
        // (symlinks resolved; case is the volume's). POSIX parity beyond this is owed.
#include <sys/stat.h>   // st_ino: FileIndexOf
#include <unistd.h>     // getpid

#include <algorithm>
#include <fstream>
#include <system_error>

namespace Arcane::Editor
{
    namespace
    {
        std::uint32_t ErrorFor(const std::error_code& ec)
        {
            if (ec == std::errc::no_such_file_or_directory) return Win32Error::kFileNotFound;
            if (ec == std::errc::permission_denied)         return Win32Error::kAccessDenied;
            return Win32Error::kInvalidFunction;
        }

        // [offset, offset + length), shorter when the file is shorter; false when it cannot be opened.
        bool ReadSpan(const std::filesystem::path& p, std::uint64_t offset, std::uint64_t length, std::string& out)
        {
            std::ifstream in(p, std::ios::binary);
            if (!in)
                return false;
            std::error_code sizeEc;   // not tellg: ReadRegularFileTest forbids sizing a whole file that way
            const std::uint64_t fileSize = std::filesystem::file_size(p, sizeEc);
            if (sizeEc)
                return false;
            const std::uint64_t want = offset >= fileSize ? 0 : std::min<std::uint64_t>(length, fileSize - offset);
            out.assign(static_cast<std::size_t>(want), '\0');
            std::streamsize got = 0;
            if (want > 0 && in.seekg(static_cast<std::streamoff>(offset)))
            {
                in.read(out.data(), static_cast<std::streamsize>(want));
                if (in.bad())   // a real I/O error; eof/fail alone is a file that shrank mid-read
                    return false;
                got = in.gcount();
            }
            out.resize(static_cast<std::size_t>(std::max<std::streamsize>(got, 0)));
            return true;
        }
    }

    FileStamp StatFile(const std::filesystem::path& path)
    {
        std::error_code ec;
        const std::filesystem::file_status st = std::filesystem::status(path, ec);
        if (ec || !std::filesystem::exists(st))
            return FileStamp{};
        std::uint64_t size = 0;
        if (std::filesystem::is_regular_file(st))
        {
            std::error_code sizeEc;
            size = std::filesystem::file_size(path, sizeEc);
            if (sizeEc)
                return FileStamp{};
        }
        std::error_code timeEc;
        const auto mtime = std::filesystem::last_write_time(path, timeEc).time_since_epoch().count();
        if (timeEc)
            return FileStamp{};
        const bool readOnly = (st.permissions() & std::filesystem::perms::owner_write) == std::filesystem::perms::none;
        return FileStamp{ true, size, static_cast<std::int64_t>(mtime), readOnly ? FileAttributes::kReadOnly : 0u };
    }

    ReadOutcome ReadFileShared(const std::filesystem::path& path, std::uint64_t maxBytes)
    {
        ReadOutcome r;
        std::error_code ec;
        if (!std::filesystem::is_regular_file(path, ec))
        {
            r.win32Error = ec ? ErrorFor(ec) : Win32Error::kFileNotFound;
            return r;
        }
        r.stamp = StatFile(path);
        if (r.stamp.size > maxBytes)
        {
            r.tooLarge = true;
            return r;
        }
        if (!ReadSpan(path, 0, r.stamp.size, r.bytes))
        {
            r.win32Error = Win32Error::kAccessDenied;
            r.bytes.clear();
            return r;
        }
        r.stamp.size = r.bytes.size();
        r.ok = true;
        return r;
    }

    std::optional<std::string> ReadRangeShared(const std::filesystem::path& path, std::uint64_t offset, std::uint64_t length)
    {
        std::string out;
        if (!ReadSpan(path, offset, length, out))
            return std::nullopt;
        return out;
    }

    std::optional<std::filesystem::path> CanonicalFilePath(const std::filesystem::path& path)
    {
        std::error_code ec;
        std::filesystem::path c = std::filesystem::canonical(path, ec);
        if (ec)
            return std::nullopt;
        return c;
    }

    std::uint64_t FileIndexOf(const std::filesystem::path& path)
    {
        struct stat st{};
        if (::stat(path.c_str(), &st) != 0)
            return 0;
        return static_cast<std::uint64_t>(st.st_ino);
    }

    const SaveFileOps& RealSaveFileOps()
    {
        static const SaveFileOps ops{};   // no Win32 seams off Windows
        return ops;
    }

    bool ProbeWriteShared(const std::filesystem::path& file)
    {
        std::fstream probe(file, std::ios::binary | std::ios::in | std::ios::out);   // opens without truncating
        return probe.is_open();
    }

    std::vector<FileHolder> ListFileHolders(const std::filesystem::path&)
    {
        return {};   // Windows-first: POSIX holder detection (e.g. /proc/*/fd, lsof) is an owed follow-up
    }

    SaveOutcome SaveFileBytes(const SaveRequest& req, const SaveFileOps&)
    {
        SaveOutcome out;
        const FileStamp before = StatFile(req.target);
        bool clearedReadOnly = false;
        const auto finish = [&](SaveStatus status) -> SaveOutcome
        {
            out.status = status;
            if (SavedOk(status))
                out.written = FingerprintOf(req.bytes, StatFile(req.target).mtime);
            else if (clearedReadOnly)
            {
                std::error_code ec;   // finding 2.5: put the read-only state back
                std::filesystem::permissions(req.target, std::filesystem::perms::owner_write,
                                             std::filesystem::perm_options::remove, ec);
            }
            return out;
        };
        const auto writeTo = [&](const std::filesystem::path& p) -> bool
        {
            std::ofstream f(p, std::ios::binary | std::ios::trunc);
            return f && f.write(req.bytes.data(), static_cast<std::streamsize>(req.bytes.size())) && f.flush();
        };

        SaveFacts facts;
        facts.targetExists = before.exists;
        facts.readOnlyAttribute = before.exists && (before.attributes & FileAttributes::kReadOnly) != 0;
        facts.underFollow = req.underFollow;
        facts.recentExternalWrite = req.recentExternalWrite;
        facts.mode = req.mode;

        switch (PlanSave(facts))
        {
        case SaveStep::RefuseReadOnly:
            return finish(SaveStatus::ReadOnlyAttribute);
        case SaveStep::AskAboutHolders:
            out.overwriteInPlaceAvailable = ProbeWriteShared(req.target);
            return finish(SaveStatus::HoldersPresent);
        case SaveStep::OverwriteInPlace:
            return finish(writeTo(req.target) ? SaveStatus::Saved : SaveStatus::WriteFailed);
        case SaveStep::ClearReadOnlyThenReplace:
        {
            std::error_code ec;
            std::filesystem::permissions(req.target, std::filesystem::perms::owner_write,
                                         std::filesystem::perm_options::add, ec);
            if (ec)
                return finish(SaveStatus::AccessDenied);
            clearedReadOnly = true;
            break;
        }
        case SaveStep::CreateNew:
        case SaveStep::ReplaceAtomic:
            break;
        }

        const std::uint32_t pid = req.pid != 0 ? req.pid : static_cast<std::uint32_t>(::getpid());
        out.tempPath = TransientSavePath(req.target, pid, NextTransientSerial());
        std::error_code ec;
        if (!writeTo(out.tempPath))
        {
            std::filesystem::remove(out.tempPath, ec);
            return finish(SaveStatus::WriteFailed);
        }
        if (before.exists)   // keep the target's mode (0600 stays 0600, +x survives) across the rename
        {
            std::error_code permEc;
            const std::filesystem::perms mode = std::filesystem::status(req.target, permEc).permissions();
            if (!permEc)
                std::filesystem::permissions(out.tempPath, mode, std::filesystem::perm_options::replace, permEc);
        }
        std::filesystem::rename(out.tempPath, req.target, ec);
        if (ec)
        {
            const SaveStatus status = ec == std::errc::permission_denied ? SaveStatus::AccessDenied : SaveStatus::WriteFailed;
            std::error_code removeEc;
            std::filesystem::remove(out.tempPath, removeEc);
            return finish(status);
        }
        return finish(SaveStatus::Saved);
    }
}
#endif   // _WIN32
