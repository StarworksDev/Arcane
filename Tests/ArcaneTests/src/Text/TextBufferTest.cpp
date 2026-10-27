// TextBuffer (text-editor spec s3.3, s3.5, s11.1): edits, nesting, undo/redo
// with selections, dirty semantics, exact line endings through undo, anchors,
// observers, the edit log -- and a property test against a std::string history.

#include <catch2/catch_test_macros.hpp>
#include <rapidcheck.h>
#include <rapidcheck/catch.h>

#include <Arcane/Text/Core/TextBuffer.hpp>
#include <Arcane/Text/Core/Utf8.hpp>

#include <algorithm>
#include <string>
#include <vector>

using namespace Arcane::Text;

namespace
{
    std::string RandomText(std::size_t maxPieces)
    {
        static const std::vector<std::string> pieces = [] {
            std::vector<std::string> p = { "a", "b", " ", "\n", "xyz" };
            std::string e;
            Utf8::Append(e, 0xE9);
            p.push_back(e);
            return p;
        }();
        const auto n = *rc::gen::inRange<std::size_t>(0, maxPieces + 1);
        std::string s;
        for (std::size_t i = 0; i < n; ++i) s += pieces[*rc::gen::inRange<std::size_t>(0, pieces.size())];
        return s;
    }

    // 1..3 ops, in range, sorted, disjoint, with strictly increasing begins.
    std::vector<EditOp> RandomOps(std::size_t size)
    {
        const auto want = *rc::gen::inRange<std::size_t>(1, 4);
        std::vector<ByteOffset> cuts;
        for (std::size_t i = 0; i < 2 * want; ++i) cuts.push_back(*rc::gen::inRange<ByteOffset>(0, size + 1));
        std::sort(cuts.begin(), cuts.end());
        std::vector<EditOp> ops;
        for (std::size_t i = 0; i + 1 < cuts.size(); i += 2)
        {
            if (!ops.empty() && cuts[i] <= ops.back().range.begin) continue;
            ops.push_back({ { cuts[i], cuts[i + 1] }, RandomText(3) });
        }
        return ops;
    }

    std::string ApplyModel(std::string s, const std::vector<EditOp>& ops)
    {
        for (auto it = ops.rbegin(); it != ops.rend(); ++it)
            s.replace(static_cast<std::size_t>(it->range.begin), static_cast<std::size_t>(it->range.Size()), it->text);
        return s;
    }

    bool RecordsSomething(const std::vector<EditOp>& ops)
    {
        return std::any_of(ops.begin(), ops.end(), [](const EditOp& op) { return !(op.range.Empty() && op.text.empty()); });
    }

    void Commit(TextBuffer& buf, const SelectionSet& sels, std::vector<EditOp> ops)
    {
        buf.BeginTransaction(sels);
        buf.Edit(ops);
        buf.EndTransaction(sels);
    }
}

TEST_CASE("TextBuffer: a batch applies in one pass and logs one entry", "[text-buffer]")
{
    TextBuffer buf(Rope::FromUtf8("one\ntwo\nthree"), EolMap{});
    const SelectionSet sels;
    CHECK_FALSE(buf.Dirty());
    CHECK(buf.Version() == 0u);
    Commit(buf, sels, { { { 0, 3 }, "ONE" }, { { 8, 8 }, "new\n" } });
    CHECK(buf.Text().ToString() == "ONE\ntwo\nnew\nthree");
    CHECK(buf.Version() == 1u);
    CHECK(buf.Dirty());
    const auto log = buf.EditsSince(0);
    REQUIRE(log.size() == 1u);
    CHECK(log[0].version == 1u);
    CHECK(log[0].firstRow == 0u);
    CHECK(log[0].lastRowBefore == 2u);
    CHECK(log[0].rowDelta == 1);
    CHECK(buf.EditsSince(1).empty());
    CHECK(buf.EditLogCovers(0));
    CHECK(buf.Snapshot().version == 1u);
    CHECK(buf.Snapshot().rope.ToString() == buf.Text().ToString());
}

TEST_CASE("TextBuffer: the one-argument constructor takes an LF-dominant EolMap", "[text-buffer]")
{
    const TextBuffer buf(Rope::FromUtf8("a\nb"));
    CHECK(buf.Text().ToString() == "a\nb");
    CHECK(buf.Eols().Dominant() == Eol::LF);
    CHECK_FALSE(buf.Eols().IsMixed());
    CHECK(buf.Eols() == EolMap{});
    CHECK(buf.Version() == 0u);
    CHECK_FALSE(buf.Dirty());
}

TEST_CASE("TextBuffer: empty transactions are dropped; nested ones are one undo step", "[text-buffer]")
{
    TextBuffer buf(Rope::FromUtf8("abc"), EolMap{});
    SelectionSet sels;
    buf.BeginTransaction(sels);
    buf.EndTransaction(sels);
    CHECK(buf.UndoDepth() == 0u);
    CHECK_FALSE(buf.Dirty());
    buf.BeginTransaction(sels);
    buf.BeginTransaction(sels);
    buf.Edit(std::vector<EditOp>{ { { 0, 0 }, "1" } });
    buf.EndTransaction(sels);
    CHECK(buf.InTransaction());
    buf.Edit(std::vector<EditOp>{ { { 4, 4 }, "2" } });
    buf.EndTransaction(sels);
    CHECK(buf.Text().ToString() == "1abc2");
    CHECK(buf.UndoDepth() == 1u);
    REQUIRE(buf.Undo(sels));
    CHECK(buf.Text().ToString() == "abc");
    CHECK(buf.Version() == 4u);   // two batches applied, two inverted
}

TEST_CASE("TextBuffer: undo restores the selections before, redo the selections after", "[text-buffer]")
{
    TextBuffer buf(Rope::FromUtf8("abc"), EolMap{});
    const SelectionSet before = SelectionSet::Cursor(1);
    const SelectionSet after = SelectionSet::Cursor(2);
    buf.BeginTransaction(before);
    buf.Edit(std::vector<EditOp>{ { { 1, 1 }, "X" } });
    buf.EndTransaction(after);
    SelectionSet sels = after;
    REQUIRE(buf.Undo(sels));
    CHECK(sels == before);
    CHECK(buf.Text().ToString() == "abc");
    REQUIRE(buf.Redo(sels));
    CHECK(sels == after);
    CHECK(buf.Text().ToString() == "aXbc");
    CHECK_FALSE(buf.Redo(sels));
}

TEST_CASE("TextBuffer: dirty follows the saved state through undo and an abandoned branch", "[text-buffer]")
{
    TextBuffer buf(Rope::FromUtf8("x"), EolMap{});
    SelectionSet s;
    const auto type = [&](const char* t) { Commit(buf, s, { { { buf.Text().Size(), buf.Text().Size() }, t } }); };
    type("a");
    buf.MarkSaved();
    CHECK_FALSE(buf.Dirty());
    type("b");
    CHECK(buf.Dirty());
    buf.Undo(s);
    CHECK_FALSE(buf.Dirty());   // back at the saved state
    buf.Undo(s);
    CHECK(buf.Dirty());
    type("c");                  // "xa" (saved) is now unreachable
    CHECK(buf.Dirty());
    buf.Undo(s);
    CHECK(buf.Text().ToString() == "x");
    CHECK(buf.Dirty());
    buf.Redo(s);
    CHECK(buf.Text().ToString() == "xc");
    CHECK(buf.Dirty());
}

TEST_CASE("TextBuffer: a deleted line break's style comes back exactly on undo", "[text-buffer]")
{
    EolMap eols(Eol::LF);
    eols.SetStyle(1, Eol::CRLF);   // a\n b\r\n c\n d
    TextBuffer buf(Rope::FromUtf8("a\nb\nc\nd"), eols);
    SelectionSet s;
    Commit(buf, s, { { { 2, 4 }, "" } });   // delete "b\n" (the CRLF break)
    CHECK(buf.Text().ToString() == "a\nc\nd");
    CHECK_FALSE(buf.Eols().IsMixed());
    REQUIRE(buf.Undo(s));
    CHECK(buf.Text().ToString() == "a\nb\nc\nd");
    CHECK(buf.Eols() == eols);
    REQUIRE(buf.Redo(s));
    CHECK_FALSE(buf.Eols().IsMixed());
}

TEST_CASE("TextBuffer: touching deletions undo as one op", "[text-buffer]")
{
    TextBuffer buf(Rope::FromUtf8("abcd"), EolMap{});
    SelectionSet s;
    Commit(buf, s, { { { 0, 1 }, "" }, { { 1, 2 }, "" } });
    CHECK(buf.Text().ToString() == "cd");
    REQUIRE(buf.Undo(s));
    CHECK(buf.Text().ToString() == "abcd");
}

TEST_CASE("TextBuffer: anchors and observers see every batch until unregistered", "[text-buffer]")
{
    struct Counter final : EditObserver
    {
        int calls = 0;
        std::uint64_t lastVersion = 0;
        void OnBufferEdited(std::span<const EditShift>, std::uint64_t version) override
        {
            ++calls;
            lastVersion = version;
        }
    };
    TextBuffer buf(Rope::FromUtf8("hello world"), EolMap{});
    AnchorSet marks;
    const AnchorSet::Id w = marks.Add({ 6, Bias::Left });
    Counter counter;
    buf.RegisterAnchors(marks);
    buf.AddObserver(counter);
    SelectionSet s;
    Commit(buf, s, { { { 0, 0 }, ">> " } });
    CHECK(marks.Get(w).offset == 9u);
    CHECK(counter.calls == 1);
    CHECK(counter.lastVersion == buf.Version());
    buf.Undo(s);
    CHECK(marks.Get(w).offset == 6u);
    CHECK(counter.calls == 2);
    buf.UnregisterAnchors(marks);
    buf.RemoveObserver(counter);
    buf.Redo(s);
    CHECK(marks.Get(w).offset == 6u);
    CHECK(counter.calls == 2);
}

TEST_CASE("TextBuffer: the edit log keeps a bounded window and says when it no longer covers a version", "[text-buffer]")
{
    TextBuffer buf(Rope::FromUtf8(""), EolMap{});
    SelectionSet s;
    for (int i = 0; i < 9000; ++i) Commit(buf, s, { { { 0, 0 }, "x" } });
    CHECK(buf.Version() == 9000u);
    CHECK_FALSE(buf.EditLogCovers(0));
    CHECK(buf.EditLogCovers(buf.Version() - 100));
    CHECK(buf.EditsSince(buf.Version() - 100).size() == 100u);
}

TEST_CASE("TextBuffer: random edit/undo/redo/save sequences match a std::string history", "[text-buffer]")
{
    rc::prop("text, invariants, dirty, undo-to-start and redo-to-end", [] {
        const std::string original = RandomText(30);
        TextBuffer buf(Rope::FromUtf8(original, 8), EolMap{});
        SelectionSet sels;
        std::vector<std::string> states{ original };   // the current branch
        std::vector<int> ids{ 0 };                       // one id per state
        std::size_t at = 0;
        int nextId = 1;
        int savedId = 0;
        const int steps = *rc::gen::inRange(1, 40);
        for (int step = 0; step < steps; ++step)
        {
            const int what = *rc::gen::inRange(0, 10);
            if (what < 5)
            {
                buf.BeginTransaction(sels);
                std::string model = states[at];
                bool recorded = false;
                const int batches = *rc::gen::inRange(1, 3);
                for (int k = 0; k < batches; ++k)
                {
                    const std::vector<EditOp> ops = RandomOps(model.size());
                    recorded = recorded || RecordsSomething(ops);
                    buf.Edit(ops);
                    model = ApplyModel(model, ops);
                }
                buf.EndTransaction(sels);
                if (recorded)
                {
                    states.resize(at + 1);
                    ids.resize(at + 1);
                    states.push_back(model);
                    ids.push_back(nextId++);
                    ++at;
                }
            }
            else if (what < 7)
            {
                const bool did = buf.Undo(sels);
                RC_ASSERT(did == (at > 0));
                if (did) --at;
            }
            else if (what < 9)
            {
                const bool did = buf.Redo(sels);
                RC_ASSERT(did == (at + 1 < states.size()));
                if (did) ++at;
            }
            else
            {
                buf.MarkSaved();
                savedId = ids[at];
            }
            RC_ASSERT(buf.Text().ToString() == states[at]);
            RC_ASSERT(buf.Text().CheckInvariants().empty());
            RC_ASSERT(buf.Dirty() == (ids[at] != savedId));
        }
        while (buf.Undo(sels)) {}
        RC_ASSERT(buf.Text().ToString() == original);
        while (buf.Redo(sels)) {}
        RC_ASSERT(buf.Text().ToString() == states.back());
    });
}

TEST_CASE("TextBuffer: Edit reports whether the batch was applied", "[text-buffer]")
{
    TextBuffer buf(Rope::FromUtf8("abc"), EolMap{});
    SelectionSet s;
    buf.BeginTransaction(s);
    CHECK(buf.Edit(std::vector<EditOp>{ { { 1, 1 }, "X" } }));
    CHECK(buf.Edit(std::vector<EditOp>{ { { 0, 0 }, "" } }));   // a no-op batch is applied (nothing to do)
    buf.EndTransaction(s);
    CHECK(buf.Text().ToString() == "aXbc");
}

#ifdef NDEBUG
TEST_CASE("TextBuffer: Release refuses an invalid batch and an Edit outside a transaction", "[text-buffer]")
{
    TextBuffer buf(Rope::FromUtf8("abc"), EolMap{});
    SelectionSet s;
    CHECK_FALSE(buf.Edit(std::vector<EditOp>{ { { 0, 0 }, "X" } }));   // outside a transaction
    buf.BeginTransaction(s);
    CHECK_FALSE(buf.Edit(std::vector<EditOp>{ { { 2, 9 }, "X" } }));   // out of range
    CHECK_FALSE(buf.Edit(std::vector<EditOp>{ { { 2, 3 }, "X" }, { { 0, 1 }, "Y" } }));   // unsorted
    buf.EndTransaction(s);
    CHECK(buf.Text().ToString() == "abc");
    CHECK(buf.Version() == 0u);
    CHECK_FALSE(buf.Dirty());
}

TEST_CASE("TextBuffer: Release refuses mutation from an observer callback", "[text-buffer]")
{
    struct Mutator final : EditObserver
    {
        TextBuffer* buf = nullptr;
        bool edited = true, undone = true;
        void OnBufferEdited(std::span<const EditShift>, std::uint64_t) override
        {
            SelectionSet s;
            edited = buf->Edit(std::vector<EditOp>{ { { 0, 0 }, "Z" } });
            undone = buf->Undo(s);
            buf->MarkSaved();
        }
    };
    TextBuffer buf(Rope::FromUtf8("abc"), EolMap{});
    Mutator m;
    m.buf = &buf;
    buf.AddObserver(m);
    SelectionSet s;
    Commit(buf, s, { { { 0, 0 }, "X" } });
    CHECK_FALSE(m.edited);
    CHECK_FALSE(m.undone);
    CHECK(buf.Text().ToString() == "Xabc");
    CHECK(buf.Dirty());
    buf.RemoveObserver(m);
}
#endif

TEST_CASE("TextBuffer: an observer may add or remove observers from its callback", "[text-buffer]")
{
    struct Plain final : EditObserver
    {
        int calls = 0;
        void OnBufferEdited(std::span<const EditShift>, std::uint64_t) override { ++calls; }
    };
    struct Remover final : EditObserver
    {
        TextBuffer* buf = nullptr;
        int calls = 0;
        void OnBufferEdited(std::span<const EditShift>, std::uint64_t) override
        {
            ++calls;
            buf->RemoveObserver(*this);
        }
    };
    struct Adder final : EditObserver
    {
        TextBuffer* buf = nullptr;
        EditObserver* other = nullptr;
        int calls = 0;
        void OnBufferEdited(std::span<const EditShift>, std::uint64_t) override
        {
            ++calls;
            buf->AddObserver(*other);
        }
    };
    TextBuffer buf(Rope::FromUtf8("abc"), EolMap{});
    SelectionSet s;
    Remover remover;
    remover.buf = &buf;
    Plain tail, added;
    buf.AddObserver(remover);
    buf.AddObserver(tail);
    Commit(buf, s, { { { 0, 0 }, "1" } });
    CHECK(remover.calls == 1);
    CHECK(tail.calls == 1);
    Commit(buf, s, { { { 0, 0 }, "2" } });
    CHECK(remover.calls == 1);   // removed afterwards
    CHECK(tail.calls == 2);
    Adder adder;
    adder.buf = &buf;
    adder.other = &added;
    buf.AddObserver(adder);
    Commit(buf, s, { { { 0, 0 }, "3" } });
    CHECK(adder.calls == 1);
    CHECK(added.calls == 0);   // added mid-pass: joins from the next batch
    Commit(buf, s, { { { 0, 0 }, "4" } });
    CHECK(added.calls == 1);
    buf.RemoveObserver(tail);
    buf.RemoveObserver(adder);
    buf.RemoveObserver(added);
}

TEST_CASE("TextBuffer: undo/redo notify observers only after the step is final", "[text-buffer]")
{
    struct Probe final : EditObserver
    {
        const TextBuffer* buf = nullptr;
        bool dirtyAtCall = true;
        std::uint64_t changeAtCall = 99;
        void OnBufferEdited(std::span<const EditShift>, std::uint64_t) override
        {
            dirtyAtCall = buf->Dirty();
            changeAtCall = buf->ChangeId();
        }
    };
    TextBuffer buf(Rope::FromUtf8("abc"), EolMap{});
    SelectionSet s;
    Commit(buf, s, { { { 0, 0 }, "X" } });
    Probe probe;
    probe.buf = &buf;
    buf.AddObserver(probe);
    REQUIRE(buf.Undo(s));
    CHECK_FALSE(probe.dirtyAtCall);   // already back at the saved state
    CHECK(probe.changeAtCall == 0u);
    buf.RemoveObserver(probe);
}

TEST_CASE("TextBuffer: touching replacements invert apart, so an anchor between them returns home", "[text-buffer][text-anchor]")
{
    TextBuffer buf(Rope::FromUtf8("ab"), EolMap{});
    AnchorSet marks;
    const AnchorSet::Id m = marks.Add({ 1, Bias::Left });
    buf.RegisterAnchors(marks);
    SelectionSet s;
    Commit(buf, s, { { { 0, 1 }, "X" }, { { 1, 2 }, "Y" } });
    CHECK(buf.Text().ToString() == "XY");
    REQUIRE(buf.Undo(s));
    CHECK(buf.Text().ToString() == "ab");
    CHECK(marks.Get(m).offset == 1u);
    buf.UnregisterAnchors(marks);
}
