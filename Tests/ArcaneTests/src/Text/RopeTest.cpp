// The rope (text-editor spec s3.1, s11.1): random Replace sequences against a
// std::string model -- text, summaries, seeks, shape invariants -- at leaf
// targets small enough to force deep trees, plus persistence and cross-thread
// snapshots.

#include <catch2/catch_test_macros.hpp>
#include <rapidcheck.h>
#include <rapidcheck/catch.h>

#include <Arcane/Text/Core/Rope.hpp>
#include <Arcane/Text/Core/Utf8.hpp>

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <string>
#include <thread>
#include <vector>

using namespace Arcane::Text;

namespace
{
    // ASCII, newlines, 2/3/4-byte UTF-8 and one invalid byte.
    std::vector<std::string> Pieces()
    {
        std::vector<std::string> p = { "a", "b", " ", "\n", "\n\n", "xyz" };
        for (const char32_t cp : { char32_t(0xE9), char32_t(0x20AC), char32_t(0x1F600) })
        {
            std::string s;
            Utf8::Append(s, cp);
            p.push_back(s);
        }
        p.push_back(std::string(1, static_cast<char>(0xFF)));
        return p;
    }

    std::string RandomText(std::size_t maxPieces)
    {
        static const std::vector<std::string> pieces = Pieces();
        const auto n = *rc::gen::inRange<std::size_t>(0, maxPieces + 1);
        std::string s;
        for (std::size_t i = 0; i < n; ++i) s += pieces[*rc::gen::inRange<std::size_t>(0, pieces.size())];
        return s;
    }

    Point ModelPoint(const std::string& s, std::size_t offset)
    {
        Point p;
        for (std::size_t i = 0; i < offset; ++i)
        {
            if (s[i] == '\n') { ++p.row; p.col = 0; }
            else ++p.col;
        }
        return p;
    }

    std::size_t ModelLineStart(const std::string& s, std::uint32_t row)
    {
        const auto newlines = static_cast<std::uint32_t>(std::count(s.begin(), s.end(), '\n'));
        std::size_t at = 0;
        for (std::uint32_t r = 0; r < std::min(row, newlines); ++r) at = s.find('\n', at) + 1;
        return at;
    }
}

TEST_CASE("Rope: summaries, rows and seeks on a small text", "[text-rope]")
{
    const Rope r = Rope::FromUtf8("ab\ncde\n\nf");   // a0 b1 \n2 c3 d4 e5 \n6 \n7 f8
    CHECK(r.Size() == 9u);
    CHECK(r.LineCount() == 4u);
    const TextSummary s = r.Summary();
    CHECK(s.newlines == 3u);
    CHECK(s.firstLineBytes == 2u);
    CHECK(s.lastLineBytes == 1u);
    CHECK(s.longestLineBytes == 3u);
    CHECK(r.LineStart(0) == 0u);
    CHECK(r.LineStart(1) == 3u);
    CHECK(r.LineStart(2) == 7u);
    CHECK(r.LineStart(3) == 8u);
    CHECK(r.LineStart(9) == 8u);   // clamped to the last row
    CHECK(r.LineEnd(0) == 2u);
    CHECK(r.LineEnd(1) == 6u);
    CHECK(r.LineEnd(2) == 7u);
    CHECK(r.LineEnd(3) == 9u);
    CHECK(r.OffsetToPoint(4) == Point{ 1, 1 });
    CHECK(r.OffsetToPoint(7) == Point{ 2, 0 });
    CHECK(r.OffsetToPoint(9) == Point{ 3, 1 });
    CHECK(r.OffsetToPoint(99) == Point{ 3, 1 });
    CHECK(r.PointToOffset({ 1, 2 }) == 5u);
    CHECK(r.PointToOffset({ 1, 99 }) == 6u);   // column clamped to the row
    CHECK(r.PointToOffset({ 7, 0 }) == 8u);    // row clamped
    CHECK(r.ByteAt(3) == 'c');
    CHECK(r.LineLength(1) == 3u);
    const Rope empty;
    CHECK(empty.Size() == 0u);
    CHECK(empty.LineCount() == 1u);
    CHECK(empty.OffsetToPoint(0) == Point{ 0, 0 });
    CHECK(empty.LineEnd(0) == 0u);
}

TEST_CASE("Rope: a long text at a tiny leaf target is a balanced multi-level tree", "[text-rope]")
{
    std::string text;
    for (int i = 0; i < 2000; ++i) text += (i % 37 == 0) ? '\n' : static_cast<char>('a' + i % 26);
    const Rope r = Rope::FromUtf8(text, 8);
    CHECK(r.CheckInvariants().empty());
    CHECK(r.Height() >= 3u);
    CHECK(r.ToString() == text);
    CHECK(r.Summary() == Summarize(text));
    CHECK(r.LeafCount() >= 2000u / 8u);
}

TEST_CASE("Rope: random Replace sequences match a std::string model", "[text-rope]")
{
    // rc::prop opens a Catch SECTION named by its description. A section with a
    // constant name inside a loop runs only once per test-case pass, so the
    // target goes INTO the name: each target is then its own section, and
    // Catch re-runs the test case until every one has run. The list covers
    // the deep-tree targets plus every leaf size TE1-3's benchmark may pick.
    for (const std::uint32_t target : { 8u, 16u, 64u, 128u, 256u, 512u, 1024u })
    {
        INFO("leaf target " << target);
        rc::prop("text, summary, seeks and shape match the model (leaf target " + std::to_string(target) + ")", [target] {
            std::string model = RandomText(60);
            Rope rope = Rope::FromUtf8(model, target);
            const int steps = *rc::gen::inRange(1, 30);
            for (int i = 0; i < steps; ++i)
            {
                const auto b = *rc::gen::inRange<std::size_t>(0, model.size() + 1);
                const auto e = *rc::gen::inRange<std::size_t>(b, model.size() + 1);
                const std::string text = RandomText(20);
                rope = rope.Replace({ b, e }, text);
                model.replace(b, e - b, text);
                RC_ASSERT(rope.ToString() == model);
                RC_ASSERT(rope.CheckInvariants().empty());
                RC_ASSERT(rope.Summary() == Summarize(model));
                RC_ASSERT(rope.LeafTarget() == target);
            }
            const auto probe = *rc::gen::inRange<std::size_t>(0, model.size() + 1);
            const Point p = ModelPoint(model, probe);
            RC_ASSERT(rope.OffsetToPoint(probe) == p);
            RC_ASSERT(rope.PointToOffset(p) == probe);
            const auto row = *rc::gen::inRange<std::uint32_t>(0, rope.LineCount() + 2);
            RC_ASSERT(rope.LineStart(row) == ModelLineStart(model, row));
            if (!model.empty())
            {
                const auto at = *rc::gen::inRange<std::size_t>(0, model.size());
                RC_ASSERT(rope.ByteAt(at) == model[at]);
            }
        });
    }
}

TEST_CASE("Rope: Replace is persistent and copies are O(1)", "[text-rope]")
{
    const Rope a = Rope::FromUtf8(std::string(5000, 'x'), 16);
    const Rope b = a.Replace({ 100, 200 }, "hello");
    CHECK(a.ToString() == std::string(5000, 'x'));
    CHECK(b.Size() == 4905u);
    CHECK(b.Substr({ 100, 105 }) == "hello");
    const Rope c = a;
    CHECK(c.SharesRootWith(a));
    CHECK_FALSE(b.SharesRootWith(a));
    CHECK(a.Append("!").Size() == 5001u);
    CHECK(a.Slice({ 10, 20 }).ToString() == std::string(10, 'x'));
}

TEST_CASE("Rope: chunks over any range concatenate to the substring", "[text-rope]")
{
    rc::prop("ForEachChunk / CopyTo / ForEachChunkWhile", [] {
        const std::string model = RandomText(80);
        const Rope rope = Rope::FromUtf8(model, 8);
        const auto b = *rc::gen::inRange<std::size_t>(0, model.size() + 1);
        const auto e = *rc::gen::inRange<std::size_t>(b, model.size() + 1);
        std::string joined;
        rope.ForEachChunk({ b, e }, [&](std::string_view c) { joined.append(c); });
        RC_ASSERT(joined == model.substr(b, e - b));
        std::string copied = "stale";
        rope.CopyTo({ b, e }, copied);
        RC_ASSERT(copied == joined);
        std::size_t calls = 0;
        rope.ForEachChunkWhile({ 0, rope.Size() }, [&](std::string_view) { return ++calls < 2; });
        RC_ASSERT(calls <= 2u);
    });
}

TEST_CASE("Rope: leaf splits prefer code point starts", "[text-rope]")
{
    std::string text;
    for (int i = 0; i < 4000; ++i) Utf8::Append(text, 0xE9);
    const Rope r = Rope::FromUtf8(text, 64);
    bool allStart = true;
    r.ForEachChunk({ 0, r.Size() }, [&](std::string_view c) {
        allStart = allStart && !Utf8::IsContinuation(static_cast<unsigned char>(c.front()));
    });
    CHECK(allStart);
    CHECK(r.CheckInvariants().empty());
}

TEST_CASE("Rope: snapshots stay intact on other threads while the owner edits", "[text-rope]")
{
    std::string model;
    for (int i = 0; i < 20000; ++i) model += static_cast<char>('a' + i % 26);
    Rope rope = Rope::FromUtf8(model, 64);
    const Rope snapshot = rope;
    std::atomic<bool> ok{ true };
    std::vector<std::thread> readers;
    for (int t = 0; t < 4; ++t)
        readers.emplace_back([snapshot, model, &ok] {
            for (int k = 0; k < 50; ++k)
            {
                const Rope local = snapshot;
                if (local.ToString() != model) ok = false;
            }
        });
    for (int i = 0; i < 2000; ++i)
    {
        const auto at = static_cast<ByteOffset>(i * 7 % 15000);
        rope = rope.Replace({ at, at + 3 }, "XY");
    }
    for (std::thread& t : readers) t.join();
    CHECK(ok.load());
    CHECK(snapshot.ToString() == model);
    CHECK(rope.CheckInvariants().empty());
}
