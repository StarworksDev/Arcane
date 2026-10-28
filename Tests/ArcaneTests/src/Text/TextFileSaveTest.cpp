// Text editor TE2-6 (spec s5.3): the save writes `.arctmp~` beside the target and
// replaces through ReplaceFileW; creates through MoveFileExW; falls back where
// ReplaceFileW is unsupported; recovers _REPLACEMENT / _2; refuses a read-only
// file; overwrites in place keeping the file index. Partial failures are
// injected through SaveFileOps. Windows only (ReplaceFileW, DACLs, named
// streams); the portable save case is in TextFilePortableTest.cpp (R3-10).
#if defined(_WIN32)
#include <catch2/catch_test_macros.hpp>

#include "TextEditor/Document/TextFileIO.hpp"

#include <Arcane/IO/TransientFiles.hpp>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <aclapi.h>
#pragma comment(lib, "advapi32.lib")   // GetNamedSecurityInfoW / SetEntriesInAclW / SetNamedSecurityInfoW

#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>
#include <vector>

using namespace Arcane::Editor;

namespace
{
    struct ScratchDir
    {
        std::filesystem::path dir;
        explicit ScratchDir(const char* name) : dir(std::filesystem::temp_directory_path() / name)
        {
            Clear();
            std::filesystem::create_directories(dir);
        }
        ~ScratchDir() { Clear(); }
        void Clear()
        {
            std::error_code ec;
            if (std::filesystem::exists(dir, ec))
                for (const auto& e : std::filesystem::recursive_directory_iterator(dir, ec))
                    ::SetFileAttributesW(e.path().c_str(), FILE_ATTRIBUTE_NORMAL);
            std::filesystem::remove_all(dir, ec);
        }
    };

    void WriteAll(const std::filesystem::path& p, std::string_view bytes)
    {
        std::ofstream(p, std::ios::binary).write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    }

    std::string ReadAll(const std::filesystem::path& p)
    {
        std::ifstream in(p, std::ios::binary);
        return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    }

    int TransientFilesIn(const std::filesystem::path& dir)
    {
        int n = 0;
        for (const auto& e : std::filesystem::directory_iterator(dir))
            if (Arcane::IsTransientSaveFile(e.path())) ++n;
        return n;
    }

    bool OnNtfs(const std::filesystem::path& dir)
    {
        wchar_t root[MAX_PATH] = {};
        wchar_t fs[MAX_PATH] = {};
        return ::GetVolumePathNameW(dir.c_str(), root, MAX_PATH)
            && ::GetVolumeInformationW(root, nullptr, 0, nullptr, nullptr, nullptr, fs, MAX_PATH)
            && std::wstring_view(fs) == L"NTFS";
    }

    // ---- DACL helpers (finding 6.16, s11.4: ReplaceFileW keeps the ACLs) ----
    // BUILTIN\Guests: a trustee a temp file never carries an EXPLICIT entry for, so
    // an explicit allow entry for it can only be the one this test added.
    std::vector<BYTE> GuestsSid()
    {
        DWORD size = SECURITY_MAX_SID_SIZE;
        std::vector<BYTE> sid(size, 0);
        if (!::CreateWellKnownSid(WinBuiltinGuestsSid, nullptr, sid.data(), &size))
            sid.clear();
        return sid;
    }

    // Adds an explicit (non-inherited) allow entry to the file's DACL.
    DWORD AddExplicitAllow(const std::filesystem::path& p, std::vector<BYTE>& sid, DWORD mask)
    {
        PACL oldDacl = nullptr;
        PSECURITY_DESCRIPTOR sd = nullptr;
        DWORD rc = ::GetNamedSecurityInfoW(p.c_str(), SE_FILE_OBJECT, DACL_SECURITY_INFORMATION,
                                           nullptr, nullptr, &oldDacl, nullptr, &sd);
        if (rc != ERROR_SUCCESS)
            return rc;
        EXPLICIT_ACCESSW ea{};
        ea.grfAccessPermissions = mask;
        ea.grfAccessMode = GRANT_ACCESS;
        ea.grfInheritance = NO_INHERITANCE;
        ea.Trustee.TrusteeForm = TRUSTEE_IS_SID;
        ea.Trustee.TrusteeType = TRUSTEE_IS_WELL_KNOWN_GROUP;
        ea.Trustee.ptstrName = reinterpret_cast<LPWSTR>(sid.data());
        PACL newDacl = nullptr;
        rc = ::SetEntriesInAclW(1, &ea, oldDacl, &newDacl);
        if (rc == ERROR_SUCCESS)
            rc = ::SetNamedSecurityInfoW(const_cast<wchar_t*>(p.c_str()), SE_FILE_OBJECT, DACL_SECURITY_INFORMATION,
                                         nullptr, nullptr, newDacl, nullptr);
        ::LocalFree(newDacl);
        ::LocalFree(sd);
        return rc;
    }

    // True when the file's DACL holds an EXPLICIT allow entry for `sid` granting `mask`.
    bool HasExplicitAllow(const std::filesystem::path& p, std::vector<BYTE>& sid, DWORD mask)
    {
        PACL dacl = nullptr;
        PSECURITY_DESCRIPTOR sd = nullptr;
        if (::GetNamedSecurityInfoW(p.c_str(), SE_FILE_OBJECT, DACL_SECURITY_INFORMATION,
                                    nullptr, nullptr, &dacl, nullptr, &sd) != ERROR_SUCCESS)
            return false;
        bool found = false;
        ACL_SIZE_INFORMATION info{};
        if (dacl && ::GetAclInformation(dacl, &info, sizeof(info), AclSizeInformation))
            for (DWORD i = 0; i < info.AceCount && !found; ++i)
            {
                void* raw = nullptr;
                if (!::GetAce(dacl, i, &raw))
                    continue;
                const auto* header = static_cast<const ACE_HEADER*>(raw);
                if (header->AceType != ACCESS_ALLOWED_ACE_TYPE || (header->AceFlags & INHERITED_ACE) != 0)
                    continue;
                auto* ace = static_cast<ACCESS_ALLOWED_ACE*>(raw);
                found = (ace->Mask & mask) == mask && ::EqualSid(reinterpret_cast<PSID>(&ace->SidStart), sid.data());
            }
        ::LocalFree(sd);
        return found;
    }

    // ---- injected partial failures ---------------------------------------
    std::uint32_t g_replaceError = 0;
    bool g_renameToBackup = false;      // simulate _2: the original now sits under the backup name
    bool g_failBackupRestore = false;   // the move back fails too

    std::uint32_t FakeReplace(const wchar_t* replaced, const wchar_t* /*replacement*/, const wchar_t* backup)
    {
        if (g_renameToBackup)
            ::MoveFileExW(replaced, backup, 0);
        return g_replaceError;
    }

    std::uint32_t FakeMove(const wchar_t* from, const wchar_t* to, std::uint32_t flags)
    {
        if (g_failBackupRestore && std::wstring_view(from).ends_with(L".bak"))
            return ERROR_ACCESS_DENIED;
        return ::MoveFileExW(from, to, flags) ? 0u : ::GetLastError();
    }

    SaveFileOps FakeOps(std::uint32_t replaceError, bool renameToBackup = false, bool failBackupRestore = false)
    {
        g_replaceError = replaceError;
        g_renameToBackup = renameToBackup;
        g_failBackupRestore = failBackupRestore;
        SaveFileOps o;
        o.replaceFile = &FakeReplace;
        o.moveFile = &FakeMove;
        return o;
    }

    // ---- injected Restart Manager answers (finding 2.7) ----------------------
    std::vector<FileHolder> OnlyThisProcess(const std::filesystem::path&)
    {
        return { FileHolder{ static_cast<std::uint32_t>(::GetCurrentProcessId()), "ArcaneEditor.exe", true } };
    }

    std::vector<FileHolder> AGameAndThisProcess(const std::filesystem::path&)
    {
        return { FileHolder{ 4242u, "Game.exe", false },
                 FileHolder{ static_cast<std::uint32_t>(::GetCurrentProcessId()), "ArcaneEditor.exe", true } };
    }
}

TEST_CASE("text save: a new file is created through the temp; an existing one is replaced", "[text-io]")
{
    const ScratchDir s("arcane-te2-save-basic");
    const std::filesystem::path p = s.dir / "notes.md";

    const SaveOutcome created = SaveFileBytes({ p, "first\n" });
    CHECK(created.status == SaveStatus::Saved);
    CHECK(ReadAll(p) == "first\n");
    CHECK(TransientFilesIn(s.dir) == 0);
    CHECK(created.written.valid);
    CHECK(created.written.size == 6u);
    CHECK(created.written.hash == HashBytes("first\n"));
    CHECK(created.written.mtime == StatFile(p).mtime);

    const std::uint64_t indexBefore = FileIndexOf(p);
    const SaveOutcome replaced = SaveFileBytes({ p, "second\n" });
    CHECK(replaced.status == SaveStatus::Saved);
    CHECK(ReadAll(p) == "second\n");
    CHECK(TransientFilesIn(s.dir) == 0);                  // temp moved in, backup deleted
    CHECK(FileIndexOf(p) != indexBefore);                 // ReplaceFileW: a new file object (spec s5.3)
}

TEST_CASE("text save: ReplaceFileW keeps the original's creation time, named streams, DACL entries and attributes", "[text-io]")
{
    const ScratchDir s("arcane-te2-save-preserve");
    if (!OnNtfs(s.dir))
    {
        WARN("the temp volume is not NTFS -- named streams and ACLs cannot be checked");
        return;
    }
    const std::filesystem::path p = s.dir / "config.ini";
    WriteAll(p, "a=1\n");
    WriteAll(p.wstring() + L":arcane.note", "kept");
    FILETIME created{};
    created.dwHighDateTime = 0x01D00000;                   // a fixed past creation time
    {
        HANDLE h = ::CreateFileW(p.c_str(), FILE_WRITE_ATTRIBUTES, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        REQUIRE(h != INVALID_HANDLE_VALUE);
        REQUIRE(::SetFileTime(h, &created, nullptr, nullptr));
        ::CloseHandle(h);
    }
    // Finding 6.16 (s11.4): an explicit DACL entry and the hidden + archive bits the
    // `.arctmp~` temp does not have -- the saved file must still carry them.
    std::vector<BYTE> guests = GuestsSid();
    REQUIRE_FALSE(guests.empty());
    REQUIRE(AddExplicitAllow(p, guests, FILE_GENERIC_READ) == ERROR_SUCCESS);
    REQUIRE(HasExplicitAllow(p, guests, FILE_GENERIC_READ));
    REQUIRE(::SetFileAttributesW(p.c_str(), FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_ARCHIVE));

    REQUIRE(SaveFileBytes({ p, "a=2\n" }).status == SaveStatus::Saved);
    CHECK(ReadAll(p) == "a=2\n");
    CHECK(ReadAll(p.wstring() + L":arcane.note") == "kept");
    WIN32_FILE_ATTRIBUTE_DATA data{};
    REQUIRE(::GetFileAttributesExW(p.c_str(), GetFileExInfoStandard, &data));
    CHECK(data.ftCreationTime.dwHighDateTime == created.dwHighDateTime);
    CHECK(data.ftCreationTime.dwLowDateTime == created.dwLowDateTime);
    CHECK(HasExplicitAllow(p, guests, FILE_GENERIC_READ));                  // the DACL entry survived ReplaceFileW
    CHECK((data.dwFileAttributes & FILE_ATTRIBUTE_HIDDEN) != 0);           // and the attributes did
    CHECK((data.dwFileAttributes & FILE_ATTRIBUTE_ARCHIVE) != 0);
    CHECK(TransientFilesIn(s.dir) == 0);
}

TEST_CASE("text save: a read-only file is refused; the confirmed removal saves", "[text-io]")
{
    const ScratchDir s("arcane-te2-save-readonly");
    const std::filesystem::path p = s.dir / "locked.txt";
    WriteAll(p, "checked in\n");
    REQUIRE(::SetFileAttributesW(p.c_str(), FILE_ATTRIBUTE_READONLY));

    const SaveOutcome refused = SaveFileBytes({ p, "mine\n" });
    CHECK(refused.status == SaveStatus::ReadOnlyAttribute);
    CHECK(ReadAll(p) == "checked in\n");
    CHECK(TransientFilesIn(s.dir) == 0);
    CHECK(SaveFileBytes({ p, "mine\n", SaveMode::OverwriteInPlace }).status == SaveStatus::ReadOnlyAttribute);

    const SaveOutcome removed = SaveFileBytes({ p, "mine\n", SaveMode::RemoveReadOnlyThenAtomic });
    CHECK(removed.status == SaveStatus::Saved);
    CHECK(ReadAll(p) == "mine\n");
    CHECK((StatFile(p).attributes & FILE_ATTRIBUTE_READONLY) == 0);
}

// Finding 2.5: the user confirmed removing the flag in order to SAVE. A save that
// then fails must leave the file's read-only (VCS lock) state as it found it.
TEST_CASE("text save: a confirmed read-only removal whose replace fails puts the read-only flag back", "[text-io]")
{
    const ScratchDir s("arcane-te2-save-readonly-restore");
    const std::filesystem::path p = s.dir / "locked.txt";
    WriteAll(p, "checked in\n");
    REQUIRE(::SetFileAttributesW(p.c_str(), FILE_ATTRIBUTE_READONLY));
    const SaveRequest req{ p, "mine\n", SaveMode::RemoveReadOnlyThenAtomic };

    const SaveOutcome intact = SaveFileBytes(req, FakeOps(ERROR_UNABLE_TO_MOVE_REPLACEMENT));
    CHECK(intact.status == SaveStatus::RecoveredOriginalIntact);
    CHECK(ReadAll(p) == "checked in\n");
    CHECK((StatFile(p).attributes & FILE_ATTRIBUTE_READONLY) != 0);

    const SaveOutcome restored = SaveFileBytes(req, FakeOps(ERROR_UNABLE_TO_MOVE_REPLACEMENT_2, true));
    CHECK(restored.status == SaveStatus::RecoveredFromBackup);
    CHECK(ReadAll(p) == "checked in\n");
    CHECK((StatFile(p).attributes & FILE_ATTRIBUTE_READONLY) != 0);    // moved back from the backup, read-only again

    const SaveOutcome stranded = SaveFileBytes(req, FakeOps(ERROR_UNABLE_TO_MOVE_REPLACEMENT_2, true, true));
    CHECK(stranded.status == SaveStatus::RecoveryFailed);
    REQUIRE(std::filesystem::exists(stranded.backupPath));
    CHECK((StatFile(stranded.backupPath).attributes & FILE_ATTRIBUTE_READONLY) != 0);   // the original, under the backup name
}

// Finding 2.7: the editor's own handles (a poll's read, another tab, the asset
// pipeline) are never a writer a replace would orphan; another program's are.
TEST_CASE("text save: this process's own handles are not holders; another program's still are", "[text-io]")
{
    const ScratchDir s("arcane-te2-save-selfholder");
    const std::filesystem::path p = s.dir / "notes.txt";
    WriteAll(p, "old\n");
    SaveFileOps ops = RealSaveFileOps();
    ops.listHolders = &OnlyThisProcess;
    CHECK(SaveFileBytes({ p, "new\n" }, ops).status == SaveStatus::Saved);   // no false "in use" banner
    CHECK(ReadAll(p) == "new\n");

    ops.listHolders = &AGameAndThisProcess;
    const SaveOutcome o = SaveFileBytes({ p, "newer\n" }, ops);
    CHECK(o.status == SaveStatus::HoldersPresent);
    REQUIRE(o.holders.size() == 1u);                                           // only the other program is named
    CHECK(o.holders[0].appName == "Game.exe");
    CHECK(ReadAll(p) == "new\n");
}

TEST_CASE("text save: ERROR_UNABLE_TO_MOVE_REPLACEMENT deletes the temp and leaves the original", "[text-io]")
{
    const ScratchDir s("arcane-te2-save-1176");
    const std::filesystem::path p = s.dir / "a.txt";
    WriteAll(p, "original\n");
    const SaveOutcome o = SaveFileBytes({ p, "new\n" }, FakeOps(ERROR_UNABLE_TO_MOVE_REPLACEMENT));
    CHECK(o.status == SaveStatus::RecoveredOriginalIntact);
    CHECK(o.win32Error == ERROR_UNABLE_TO_MOVE_REPLACEMENT);
    CHECK(ReadAll(p) == "original\n");
    CHECK(TransientFilesIn(s.dir) == 0);
    CHECK_FALSE(SavedOk(o.status));
}

TEST_CASE("text save: ERROR_UNABLE_TO_MOVE_REPLACEMENT_2 moves the backup back to the original name", "[text-io]")
{
    const ScratchDir s("arcane-te2-save-1177");
    const std::filesystem::path p = s.dir / "a.txt";
    WriteAll(p, "original\n");
    const SaveOutcome o = SaveFileBytes({ p, "new\n" }, FakeOps(ERROR_UNABLE_TO_MOVE_REPLACEMENT_2, true));
    CHECK(o.status == SaveStatus::RecoveredFromBackup);
    CHECK(ReadAll(p) == "original\n");
    CHECK(TransientFilesIn(s.dir) == 0);
}

TEST_CASE("text save: when the move back fails too, the outcome names both surviving files", "[text-io]")
{
    const ScratchDir s("arcane-te2-save-1177-stranded");
    const std::filesystem::path p = s.dir / "a.txt";
    WriteAll(p, "original\n");
    const SaveOutcome o = SaveFileBytes({ p, "new\n" }, FakeOps(ERROR_UNABLE_TO_MOVE_REPLACEMENT_2, true, true));
    CHECK(o.status == SaveStatus::RecoveryFailed);
    REQUIRE(std::filesystem::exists(o.backupPath));
    REQUIRE(std::filesystem::exists(o.tempPath));
    CHECK(ReadAll(o.backupPath) == "original\n");         // nothing lost: the original under the backup name...
    CHECK(ReadAll(o.tempPath) == "new\n");                // ...and the new bytes under the temp name
}

TEST_CASE("text save: an unsupported ReplaceFileW falls back to MoveFileExW(REPLACE_EXISTING)", "[text-io]")
{
    const ScratchDir s("arcane-te2-save-fallback");
    const std::filesystem::path p = s.dir / "a.txt";
    WriteAll(p, "original\n");
    const SaveOutcome o = SaveFileBytes({ p, "new\n" }, FakeOps(ERROR_INVALID_FUNCTION));
    CHECK(o.status == SaveStatus::SavedWithoutAclPreservation);
    CHECK(SavedOk(o.status));
    CHECK(ReadAll(p) == "new\n");
    CHECK(TransientFilesIn(s.dir) == 0);
    const SaveOutcome o2 = SaveFileBytes({ p, "newer\n" }, FakeOps(ERROR_NOT_SUPPORTED));
    CHECK(o2.status == SaveStatus::SavedWithoutAclPreservation);
    CHECK(ReadAll(p) == "newer\n");
}

TEST_CASE("text save: overwrite in place keeps the file object; an unheld file probes as write-shareable", "[text-io]")
{
    const ScratchDir s("arcane-te2-save-inplace");
    const std::filesystem::path p = s.dir / "a.log";
    WriteAll(p, "a long original line\n");
    CHECK(ProbeWriteShared(p));
    const std::uint64_t index = FileIndexOf(p);
    const SaveOutcome o = SaveFileBytes({ p, "short\n", SaveMode::OverwriteInPlace });
    CHECK(o.status == SaveStatus::Saved);
    CHECK(ReadAll(p) == "short\n");                       // truncated to the new length
    CHECK(FileIndexOf(p) == index);                       // the same file: a writer keeps writing into it
    CHECK(TransientFilesIn(s.dir) == 0);
}

// Review carry: the self-save classifier compares size + mtime against the stamp the save
// records, so the recorded fingerprint must equal a later StatFile on every save path.
TEST_CASE("text save: the written fingerprint equals a later StatFile on every path", "[text-io]")
{
    const ScratchDir s("arcane-te2-save-stamp");
    const std::filesystem::path p = s.dir / "stamp.txt";
    const auto sameAsStat = [&](const SaveOutcome& o)
    {
        REQUIRE(SavedOk(o.status));
        const FileStamp now = StatFile(p);
        const FileStamp written{ true, o.written.size, o.written.mtime, now.attributes };
        CHECK(SameStamp(written, now));
        CHECK(o.written.size == now.size);
    };
    sameAsStat(SaveFileBytes({ p, "created\n" }));                                          // create path
    sameAsStat(SaveFileBytes({ p, "replaced, longer\n" }));                                 // ReplaceFileW
    sameAsStat(SaveFileBytes({ p, "in place\n", SaveMode::OverwriteInPlace }));             // overwrite in place
    sameAsStat(SaveFileBytes({ p, "fallback\n" }, FakeOps(ERROR_INVALID_FUNCTION)));        // MoveFileExW fallback
}
#endif   // _WIN32
