// Rope leaf-size benchmark (text-editor spec s3.1, s11.5). The hidden
// [.][text-bench] case measures 128..1024-byte leaf targets on a 100 MB
// synthetic log and writes rope-leaf-bench.csv to TEMP; run it in RELEASE.
// The [text-rope] smoke case runs the same harness at 1 MB in every suite run,
// so the harness itself stays correct.

#include <catch2/catch_test_macros.hpp>

#include <Arcane/Text/Core/Rope.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <random>
#include <string>
#include <thread>
#include <vector>

using namespace Arcane::Text;

namespace
{
    using Clock = std::chrono::steady_clock;

    double MsSince(Clock::time_point t0) { return std::chrono::duration<double, std::milli>(Clock::now() - t0).count(); }

    // Lines shaped like Arcane's logger output (spec s11.5: "open a 100 MB log").
    std::string MakeLog(std::size_t targetBytes)
    {
        static const char* const levels[] = { "info", "warn", "error", "debug" };
        std::string s;
        s.reserve(targetBytes + 256);
        std::mt19937_64 rng(42);
        char line[256];
        for (std::uint64_t i = 0; s.size() < targetBytes; ++i)
        {
            const char* msg = (rng() % 5 == 0) ? "asset cook finished for Content/Textures/stone_albedo.png (2048x2048, BC7)" : "tick";
            const int n = std::snprintf(line, sizeof line, "[2026-10-07 12:%02u:%02u.%03u] [%s] [Editor] frame %llu: %s\n",
                                        static_cast<unsigned>((i / 60000) % 60), static_cast<unsigned>((i / 1000) % 60),
                                        static_cast<unsigned>(i % 1000), levels[rng() % 4],
                                        static_cast<unsigned long long>(i), msg);
            s.append(line, static_cast<std::size_t>(n));
        }
        return s;
    }

    struct BenchSize { std::size_t logBytes; int edits; int seeks; int threadedEdits; };

    struct BenchResult
    {
        std::uint32_t leafTarget = 0;
        double buildMs = 0;
        double editNs = 0;          // per random edit
        double rowSeekNs = 0;       // per LineStart(random row)
        double pointSeekNs = 0;     // per OffsetToPoint(random offset)
        double threadedEditNs = 0;  // per edit + snapshot hand-off while 3 readers copy 4 KB from snapshots
        double heapBytesPerByte = 0;
        std::size_t leaves = 0;
        bool correct = false;       // the rope still equals a model after the edits
    };

    BenchResult RunLeafBench(std::uint32_t target, const std::string& log, const BenchSize& size)
    {
        BenchResult r;
        r.leafTarget = target;
        auto t0 = Clock::now();
        Rope rope = Rope::FromUtf8(log, target);
        r.buildMs = MsSince(t0);
        r.heapBytesPerByte = double(rope.HeapBytes()) / double(log.size());
        r.leaves = rope.LeafCount();

        // Random edits: 90% one-byte insert, 9% one-byte delete, 1% 1 KB paste.
        std::mt19937_64 rng(7);
        const std::string paste(1024, 'p');
        std::string model = size.logBytes <= (1u << 20) ? log : std::string();   // the model is kept only for the small smoke size
        t0 = Clock::now();
        for (int i = 0; i < size.edits; ++i)
        {
            const ByteOffset at = rng() % (rope.Size() + 1);
            const unsigned kind = static_cast<unsigned>(rng() % 100);
            if (kind < 90)
            {
                rope = rope.Replace({ at, at }, "x");
                if (!model.empty()) model.insert(static_cast<std::size_t>(at), "x");
            }
            else if (kind < 99 && at < rope.Size())
            {
                rope = rope.Replace({ at, at + 1 }, "");
                if (!model.empty()) model.erase(static_cast<std::size_t>(at), 1);
            }
            else
            {
                rope = rope.Replace({ at, at }, paste);
                if (!model.empty()) model.insert(static_cast<std::size_t>(at), paste);
            }
        }
        r.editNs = MsSince(t0) * 1e6 / size.edits;
        r.correct = rope.CheckInvariants().empty() && (model.empty() || rope.ToString() == model);

        // Row and point seeks.
        const std::uint32_t rows = rope.LineCount();
        volatile ByteOffset sink = 0;
        t0 = Clock::now();
        for (int i = 0; i < size.seeks; ++i) sink = sink + rope.LineStart(static_cast<std::uint32_t>(rng() % rows));
        r.rowSeekNs = MsSince(t0) * 1e6 / size.seeks;
        t0 = Clock::now();
        for (int i = 0; i < size.seeks; ++i) sink = sink + rope.OffsetToPoint(rng() % (rope.Size() + 1)).row;
        r.pointSeekNs = MsSince(t0) * 1e6 / size.seeks;

        // Snapshot cost across threads: after each edit the owner publishes a
        // snapshot (an O(1) copy) into a bounded queue; 3 readers each copy 4 KB
        // out of whatever snapshot they take and drop it, so node releases (the
        // atomic decrements) happen on reader threads too.
        std::mutex mu;
        std::condition_variable cv;
        std::deque<Rope> queue;
        bool done = false;
        std::atomic<std::uint64_t> readBytes{ 0 };
        std::vector<std::thread> readers;
        for (int t = 0; t < 3; ++t)
            readers.emplace_back([&, t] {
                std::mt19937_64 local(100 + t);
                std::string buf;
                for (;;)
                {
                    Rope snap;
                    {
                        std::unique_lock lock(mu);
                        cv.wait(lock, [&] { return done || !queue.empty(); });
                        if (queue.empty()) return;
                        snap = std::move(queue.front());
                        queue.pop_front();
                    }
                    const ByteOffset at = local() % (snap.Size() + 1);
                    snap.CopyTo({ at, at + 4096 }, buf);
                    readBytes += buf.size();
                }
            });
        t0 = Clock::now();
        for (int i = 0; i < size.threadedEdits; ++i)
        {
            const ByteOffset at = rng() % (rope.Size() + 1);
            rope = rope.Replace({ at, at }, "y");
            {
                std::lock_guard lock(mu);
                if (queue.size() >= 64) queue.pop_front();   // the owner never waits on a slow reader
                queue.push_back(rope);
            }
            cv.notify_one();
        }
        r.threadedEditNs = MsSince(t0) * 1e6 / size.threadedEdits;
        {
            std::lock_guard lock(mu);
            done = true;
        }
        cv.notify_all();
        for (std::thread& t : readers) t.join();
        r.correct = r.correct && rope.CheckInvariants().empty();
        return r;
    }

    std::string CsvRow(const BenchResult& r)
    {
        char line[256];
        std::snprintf(line, sizeof line, "%u,%.1f,%.0f,%.0f,%.0f,%.0f,%.3f,%zu", r.leafTarget, r.buildMs, r.editNs, r.rowSeekNs,
                      r.pointSeekNs, r.threadedEditNs, r.heapBytesPerByte, r.leaves);
        return line;
    }
}

TEST_CASE("Rope bench harness: every leaf target survives the workloads at 1 MB", "[text-rope]")
{
    const std::string log = MakeLog(std::size_t(1) << 20);
    for (const std::uint32_t target : { 128u, 256u, 512u, 1024u })
    {
        INFO("leaf target " << target);
        const BenchResult r = RunLeafBench(target, log, { std::size_t(1) << 20, 2000, 2000, 500 });
        CHECK(r.correct);
        CHECK(r.leaves >= log.size() / target);
        CHECK(r.leaves <= 2 * log.size() / target + 1);
    }
}

TEST_CASE("Rope leaf-size benchmark: 100 MB log, 128..1024 B leaves (Release)", "[.][text-bench]")
{
    const BenchSize size{ std::size_t(100) << 20, 200000, 1000000, 20000 };
    const std::string log = MakeLog(size.logBytes);
    std::vector<std::string> rows{ "leafTarget,buildMs,editNs,rowSeekNs,pointSeekNs,threadedEditNs,heapBytesPerByte,leaves" };
    for (const std::uint32_t target : { 128u, 256u, 512u, 1024u })
    {
        std::vector<BenchResult> runs;
        for (int k = 0; k < 3; ++k) runs.push_back(RunLeafBench(target, log, size));
        const auto median = [&](double BenchResult::*field) {
            std::vector<double> v;
            for (const BenchResult& r : runs) v.push_back(r.*field);
            std::sort(v.begin(), v.end());
            return v[1];
        };
        BenchResult m = runs[0];
        m.buildMs = median(&BenchResult::buildMs);
        m.editNs = median(&BenchResult::editNs);
        m.rowSeekNs = median(&BenchResult::rowSeekNs);
        m.pointSeekNs = median(&BenchResult::pointSeekNs);
        m.threadedEditNs = median(&BenchResult::threadedEditNs);
        CHECK(m.correct);
        rows.push_back(CsvRow(m));
        WARN(rows.back());
    }
    const char* temp = std::getenv("TEMP");
    REQUIRE(temp != nullptr);
    std::ofstream out(std::filesystem::path(temp) / "rope-leaf-bench.csv");
    for (const std::string& line : rows) out << line << '\n';
}
