// Text editor TE2-7 (spec s5.3): a second process holds the file with a chosen
// sharing mode; the save reports holders (Restart Manager), a sharing
// violation, whether overwrite in place is possible, and succeeds by the right
// route once the user picks one. Windows only (Restart Manager, share modes,
// the Windows-only fixture exe) -- R3-10.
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

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>

using namespace Arcane::Editor;

namespace
{
    struct ScratchDir
    {
        std::filesystem::path dir;
        explicit ScratchDir(const char* name) : dir(std::filesystem::temp_directory_path() / name)
        {
            std::error_code ec;
            std::filesystem::remove_all(dir, ec);
            std::filesystem::create_directories(dir);
        }
        ~ScratchDir()
        {
            std::error_code ec;
            std::filesystem::remove_all(dir, ec);
        }
    };

    void WriteAll(const std::filesystem::path& p, std::string_view bytes)
    {
        std::ofstream(p, std::ios::binary).write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    }

    std::string Read(const std::filesystem::path& p) { return ReadFileShared(p, 1u << 20).bytes; }

    int TransientFilesIn(const std::filesystem::path& dir)
    {
        int n = 0;
        for (const auto& e : std::filesystem::directory_iterator(dir))
            if (Arcane::IsTransientSaveFile(e.path())) ++n;
        return n;
    }

    std::filesystem::path FixtureExe()
    {
        wchar_t buf[MAX_PATH] = {};
        ::GetModuleFileNameW(nullptr, buf, MAX_PATH);
        return (std::filesystem::path(buf).parent_path() / ".." / "text-file-holder-fixture" /
                "text-file-holder-fixture.exe").lexically_normal();
    }

    // A real second process holding `file` until Release() / destruction.
    class HeldFile
    {
    public:
        HeldFile(const std::filesystem::path& file, const wchar_t* access, const wchar_t* share)
        {
            REQUIRE(std::filesystem::exists(FixtureExe()));
            SECURITY_ATTRIBUTES sa{ sizeof(sa), nullptr, TRUE };
            HANDLE outRead = nullptr, outWrite = nullptr, inRead = nullptr;
            REQUIRE(::CreatePipe(&outRead, &outWrite, &sa, 0));
            REQUIRE(::CreatePipe(&inRead, &m_stdinWrite, &sa, 0));
            ::SetHandleInformation(outRead, HANDLE_FLAG_INHERIT, 0);
            ::SetHandleInformation(m_stdinWrite, HANDLE_FLAG_INHERIT, 0);
            STARTUPINFOW si{};
            si.cb = sizeof(si);
            si.dwFlags = STARTF_USESTDHANDLES;
            si.hStdInput = inRead;
            si.hStdOutput = outWrite;
            si.hStdError = outWrite;
            std::wstring cmd = L"\"" + FixtureExe().wstring() + L"\" \"" + file.wstring() + L"\" " + access + L" " + share;
            PROCESS_INFORMATION pi{};
            const BOOL ok = ::CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi);
            ::CloseHandle(inRead);
            ::CloseHandle(outWrite);
            REQUIRE(ok);
            m_process = pi.hProcess;
            ::CloseHandle(pi.hThread);
            std::string line;
            char c = 0;
            DWORD got = 0;
            while (::ReadFile(outRead, &c, 1, &got, nullptr) && got == 1 && c != '\n')
                line.push_back(c);
            ::CloseHandle(outRead);
            INFO("fixture said: " << line);
            REQUIRE(line.starts_with("HELD "));
            m_pid = static_cast<std::uint32_t>(std::stoul(line.substr(5)));
        }
        ~HeldFile() { Release(); }
        HeldFile(const HeldFile&) = delete;
        HeldFile& operator=(const HeldFile&) = delete;
        void Release()
        {
            if (m_stdinWrite) { ::CloseHandle(m_stdinWrite); m_stdinWrite = nullptr; }
            if (m_process) { ::WaitForSingleObject(m_process, 10000); ::CloseHandle(m_process); m_process = nullptr; }
        }
        [[nodiscard]] std::uint32_t Pid() const { return m_pid; }

    private:
        HANDLE m_stdinWrite = nullptr;
        HANDLE m_process = nullptr;
        std::uint32_t m_pid = 0;
    };

    bool Names(const std::vector<FileHolder>& holders, std::uint32_t pid)
    {
        return std::any_of(holders.begin(), holders.end(), [&](const FileHolder& h) { return h.pid == pid; });
    }
}

TEST_CASE("text holders: the Restart Manager names this process while it holds the file", "[text-io]")
{
    const ScratchDir s("arcane-te2-holders-self");
    const std::filesystem::path p = s.dir / "self.log";
    WriteAll(p, "x");
    HANDLE h = ::CreateFileW(p.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                             nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    REQUIRE(h != INVALID_HANDLE_VALUE);
    const std::vector<FileHolder> held = ListFileHolders(p);
    ::CloseHandle(h);
    CHECK(std::any_of(held.begin(), held.end(), [](const FileHolder& f)
                      { return f.thisProcess && f.pid == ::GetCurrentProcessId() && !f.appName.empty(); }));
    CHECK(ListFileHolders(p).empty());
    CHECK(RealSaveFileOps().listHolders == &ListFileHolders);
}

// Finding 2.7: the editor's own short-lived read handle is listed by the Restart
// Manager (above) but is no reason to ask -- the save goes straight through.
TEST_CASE("text holders: a handle this process holds never raises the holders question", "[text-io]")
{
    const ScratchDir s("arcane-te2-holders-own");
    const std::filesystem::path p = s.dir / "own.txt";
    WriteAll(p, "old\n");
    HANDLE h = ::CreateFileW(p.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                             nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    REQUIRE(h != INVALID_HANDLE_VALUE);
    const SaveOutcome o = SaveFileBytes({ p, "new\n" });
    ::CloseHandle(h);
    CHECK(o.status == SaveStatus::Saved);
    CHECK(Read(p) == "new\n");
    CHECK(TransientFilesIn(s.dir) == 0);
}

TEST_CASE("text holders: a writer without delete sharing -> holders, then in use, then overwrite in place", "[text-io]")
{
    const ScratchDir s("arcane-te2-holders-writer");
    const std::filesystem::path p = s.dir / "game.log";
    WriteAll(p, "old\n");
    HeldFile held(p, L"w", L"rw");

    const SaveOutcome a = SaveFileBytes({ p, "new\n" });
    CHECK(a.status == SaveStatus::HoldersPresent);
    CHECK(Names(a.holders, held.Pid()));
    CHECK(a.overwriteInPlaceAvailable);

    const SaveOutcome b = SaveFileBytes({ p, "new\n", SaveMode::AtomicSkipHolderCheck });   // "Save anyway"
    INFO("ReplaceFileW reported " << b.win32Error);
    CHECK(b.status == SaveStatus::SharingViolation);
    CHECK(b.overwriteInPlaceAvailable);
    CHECK(Read(p) == "old\n");
    CHECK(TransientFilesIn(s.dir) == 0);

    const SaveOutcome c = SaveFileBytes({ p, "new\n", SaveMode::OverwriteInPlace });
    CHECK(c.status == SaveStatus::Saved);
    CHECK(Read(p) == "new\n");
}

TEST_CASE("text holders: a reader that shares only read -> in use, no overwrite in place, Retry after release", "[text-io]")
{
    const ScratchDir s("arcane-te2-holders-reader");
    const std::filesystem::path p = s.dir / "data.csv";
    WriteAll(p, "old\n");
    HeldFile held(p, L"r", L"r");

    const SaveOutcome b = SaveFileBytes({ p, "new\n", SaveMode::AtomicSkipHolderCheck });
    CHECK(b.status == SaveStatus::SharingViolation);
    CHECK_FALSE(b.overwriteInPlaceAvailable);
    CHECK(SaveFileBytes({ p, "new\n", SaveMode::OverwriteInPlace }).status == SaveStatus::SharingViolation);
    CHECK(Read(p) == "old\n");

    held.Release();
    const SaveOutcome retry = SaveFileBytes({ p, "new\n" });
    CHECK(retry.status == SaveStatus::Saved);
    CHECK(Read(p) == "new\n");
}

TEST_CASE("text holders: a logger that shares delete -> holders; Save anyway replaces and detaches it", "[text-io]")
{
    const ScratchDir s("arcane-te2-holders-logger");
    const std::filesystem::path p = s.dir / "editor.log";
    WriteAll(p, "old\n");
    HeldFile held(p, L"w", L"rwd");

    const SaveOutcome a = SaveFileBytes({ p, "new\n" });
    CHECK(a.status == SaveStatus::HoldersPresent);
    CHECK(Names(a.holders, held.Pid()));

    const SaveOutcome b = SaveFileBytes({ p, "new\n", SaveMode::AtomicSkipHolderCheck });
    CHECK(b.status == SaveStatus::Saved);
    CHECK(Read(p) == "new\n");
}

TEST_CASE("text holders: a followed or recently written file asks even with no holder", "[text-io]")
{
    const ScratchDir s("arcane-te2-holders-follow");
    const std::filesystem::path p = s.dir / "tail.log";
    WriteAll(p, "old\n");
    SaveRequest followed{ p, "new\n" };
    followed.underFollow = true;
    const SaveOutcome a = SaveFileBytes(followed);
    CHECK(a.status == SaveStatus::HoldersPresent);
    CHECK(a.holders.empty());
    SaveRequest recent{ p, "new\n" };
    recent.recentExternalWrite = true;
    CHECK(SaveFileBytes(recent).status == SaveStatus::HoldersPresent);
    CHECK(Read(p) == "old\n");
}
#endif   // _WIN32
