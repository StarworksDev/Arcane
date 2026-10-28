#include "TextEditor/Document/TextFileIO.hpp"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <algorithm>
#include <string_view>

namespace Arcane::Editor
{
    namespace
    {
        // Every text-editor open shares all three ways (spec s5.3).
        constexpr DWORD kShareAll = FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE;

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
}
#else   // !_WIN32 (R3-10): the portable path. A POSIX open never excludes a writer, so
        // there is no share mode to ask for; identity is std::filesystem::canonical
        // (symlinks resolved; case is the volume's). POSIX parity beyond this is owed.
#include <sys/stat.h>   // st_ino: FileIndexOf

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
            in.seekg(0, std::ios::end);
            const std::streamoff size = in.tellg();
            if (!in || size < 0)
                return false;
            in.seekg(0);
            const std::uint64_t fileSize = static_cast<std::uint64_t>(size);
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
}
#endif   // _WIN32
