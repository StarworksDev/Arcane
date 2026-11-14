// Text editor TE2-17 (D-R10): measures the default of editor.text.follow.maxDebounceMs
// and prints it (hidden tag: run by hand from the exe dir; it writes 64 MiB to TEMP).
//
// M = the median wall time over 5 runs of rewriting a 64 MiB file IN PLACE (same
// size, 64 KiB writes, then FlushFileBuffers): the slowest one-shot non-growth
// replacement a real tool performs on a large text file -- the only case the cap
// decides (growth after a truncation settles by D-R10's growth rule first).
// Rule: clamp(roundUp100(2 x M), 2000, 10000) ms. The floor is two polls at
// editor.text.watchPollSeconds' default (1 s): a replacement that ends within two
// polls settles by D-R10's two-agreeing-polls rule anyway. Windows only (Win32
// handles; the measuring machine is the Windows desk -- R3-10).
#if defined(_WIN32)
#include <catch2/catch_test_macros.hpp>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <string>
#include <vector>

TEST_CASE("text measure: editor.text.follow.maxDebounceMs", "[.text-measure]")
{
    const std::filesystem::path p = std::filesystem::temp_directory_path() / "arcane-te2-measure-rewrite.log";
    const std::size_t size = std::size_t{ 64 } << 20;
    const std::size_t chunkSize = std::size_t{ 64 } << 10;
    std::string chunk(chunkSize, 'a');
    {
        const HANDLE h = ::CreateFileW(p.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        REQUIRE(h != INVALID_HANDLE_VALUE);
        for (std::size_t done = 0; done < size; done += chunkSize)
        {
            DWORD wrote = 0;
            REQUIRE(::WriteFile(h, chunk.data(), static_cast<DWORD>(chunkSize), &wrote, nullptr));
        }
        REQUIRE(::FlushFileBuffers(h));
        ::CloseHandle(h);
    }
    std::vector<double> runs;
    for (int run = 0; run < 5; ++run)
    {
        chunk.assign(chunkSize, static_cast<char>('b' + run));
        const HANDLE h = ::CreateFileW(p.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                       nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        REQUIRE(h != INVALID_HANDLE_VALUE);
        const auto t0 = std::chrono::steady_clock::now();
        for (std::size_t done = 0; done < size; done += chunkSize)
        {
            DWORD wrote = 0;
            REQUIRE(::WriteFile(h, chunk.data(), static_cast<DWORD>(chunkSize), &wrote, nullptr));
        }
        REQUIRE(::FlushFileBuffers(h));
        const auto t1 = std::chrono::steady_clock::now();
        ::CloseHandle(h);
        runs.push_back(std::chrono::duration<double, std::milli>(t1 - t0).count());
    }
    std::vector<double> sorted = runs;
    std::sort(sorted.begin(), sorted.end());
    const double m = sorted[2];
    const auto value = std::clamp<std::uint32_t>(static_cast<std::uint32_t>(std::ceil(2.0 * m / 100.0) * 100.0), 2000u, 10000u);
    std::printf("maxDebounceMs: runs %.1f %.1f %.1f %.1f %.1f ms, M = %.1f ms -> default %u ms\n",
                runs[0], runs[1], runs[2], runs[3], runs[4], m, value);
    std::filesystem::remove(p);
    SUCCEED();
}
#endif   // _WIN32
