#pragma once

// The text editor's rope (spec s3.1): a persistent, balanced B+ tree of byte
// leaves. A concrete rope written for Arcane, INFORMED BY the design of Zed's
// sum_tree (Apache-2.0; attribution in NOTICE.md). It is not a port of
// sum_tree's generic Summary/Dimension machinery, and Zed's GPL rope/text
// crates were design reference only.
//
// - Leaves hold raw bytes: normally UTF-8, and an invalid-UTF-8 file keeps its
//   bytes unchanged (spec s3.5). Leaf splits prefer a byte that is not a UTF-8
//   continuation byte, but nothing relies on that: readers that decode across
//   a chunk boundary copy a window first (Graphemes, FileCodec).
// - Every node caches a TextSummary. Offset <-> Point seeks are O(log n) by
//   seeking on one dimension while accumulating the other, so no line table is
//   rebuilt per edit.
// - Persistent: Replace copies only the touched path. A copy of a Rope is O(1)
//   and immutable, and node refcounts are atomic, so a RopeSnapshot can be read
//   on another thread while the owner keeps editing.
// - Shape: every leaf of a multi-leaf rope holds [leafTarget/2, leafTarget]
//   bytes, every non-root internal node has [kRopeMinChildren, kRopeMaxChildren]
//   children (an internal root has at least 2), and all leaves sit at one depth.
//   CheckInvariants() verifies all of it.

#include <Arcane/Text/Core/TextTypes.hpp>

#include <Arcane/Core/Constant.hpp>
#include <Arcane/Modules/ArcaneTextApi.hpp>

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace Arcane::Text
{
    ARC_CONSTANT("measured (TE1-3, Release, 100 MB log, medians of 3 runs): 1024 B leaves were the fastest of 128/256/512/1024 on random edits (34.0 us), row seeks (1.26 us) and cross-thread edit+snapshot (37.8 us) and have the lowest node count (102401 leaves, 1.12 heap bytes per byte) -- see the TE1-3 report")
    inline constexpr std::uint32_t kRopeLeafTarget = 1024;
    ARC_CONSTANT("B+ tree fan-out: a data-structure invariant; min = max / 2 keeps every split legal")
    inline constexpr std::uint32_t kRopeMaxChildren = 12;
    ARC_CONSTANT("B+ tree fan-out: half of kRopeMaxChildren (the split invariant)")
    inline constexpr std::uint32_t kRopeMinChildren = 6;
    ARC_CONSTANT("smallest accepted leaf target: the +-3 byte code-point search must fit inside [target/2, target]")
    inline constexpr std::uint32_t kRopeMinLeafTarget = 8;
    ARC_CONSTANT("largest accepted leaf target: leaf summaries count bytes in 32 bits with room to spare")
    inline constexpr std::uint32_t kRopeMaxLeafTarget = 65536;

    struct TextSummary
    {
        std::uint64_t bytes = 0;
        std::uint32_t newlines = 0;
        std::uint32_t lastLineBytes = 0;      // bytes after the last '\n' (all of them when there is none)
        std::uint32_t longestLineBytes = 0;   // the longest row, its '\n' excluded
        std::uint32_t firstLineBytes = 0;     // bytes before the first '\n' (all of them when there is none)

        friend constexpr bool operator==(const TextSummary&, const TextSummary&) = default;
    };

    [[nodiscard]] ARC_TEXT_API TextSummary Summarize(std::string_view bytes) noexcept;
    [[nodiscard]] ARC_TEXT_API TextSummary Combine(const TextSummary& a, const TextSummary& b) noexcept;

    namespace Detail
    {
        struct RopeNode;
        ARC_TEXT_API void DestroyNode(const RopeNode* node) noexcept;   // Rope.cpp; exported: the inline ~NodeRef calls it in every consumer

        // An intrusive, thread-safe reference to an immutable node.
        class NodeRef
        {
        public:
            NodeRef() noexcept = default;
            explicit NodeRef(const RopeNode* adopt) noexcept;
            NodeRef(const NodeRef& other) noexcept;
            NodeRef(NodeRef&& other) noexcept : m_node(std::exchange(other.m_node, nullptr)) {}
            NodeRef& operator=(NodeRef other) noexcept
            {
                std::swap(m_node, other.m_node);
                return *this;
            }
            ~NodeRef();

            [[nodiscard]] const RopeNode* get() const noexcept { return m_node; }
            const RopeNode* operator->() const noexcept { return m_node; }
            const RopeNode& operator*() const noexcept { return *m_node; }
            explicit operator bool() const noexcept { return m_node != nullptr; }

        private:
            const RopeNode* m_node = nullptr;
        };

        struct RopeNode
        {
            mutable std::atomic<std::uint32_t> refs{ 0 };
            std::uint32_t        height = 0;   // 0 = leaf
            TextSummary          summary{};
            std::string          leaf;         // height 0 only
            std::vector<NodeRef> children;     // height > 0 only
        };

        inline NodeRef::NodeRef(const RopeNode* adopt) noexcept : m_node(adopt)
        {
            if (m_node) m_node->refs.fetch_add(1, std::memory_order_relaxed);
        }

        inline NodeRef::NodeRef(const NodeRef& other) noexcept : m_node(other.m_node)
        {
            if (m_node) m_node->refs.fetch_add(1, std::memory_order_relaxed);
        }

        inline NodeRef::~NodeRef()
        {
            if (m_node && m_node->refs.fetch_sub(1, std::memory_order_acq_rel) == 1) DestroyNode(m_node);
        }

        // Calls f on every leaf piece inside [b, e); stops early when f returns false.
        template <class F>
        bool VisitChunks(const RopeNode& n, ByteOffset base, ByteOffset b, ByteOffset e, F& f)
        {
            if (n.height == 0)
            {
                const ByteOffset lo = std::max(b, base) - base;
                const ByteOffset hi = std::min<ByteOffset>(e, base + n.leaf.size()) - base;
                if (lo < hi) return f(std::string_view(n.leaf).substr(static_cast<std::size_t>(lo), static_cast<std::size_t>(hi - lo)));
                return true;
            }
            for (const NodeRef& c : n.children)
            {
                const ByteOffset size = c->summary.bytes;
                if (base + size > b && base < e && !VisitChunks(*c, base, b, e, f)) return false;
                base += size;
                if (base >= e) break;
            }
            return true;
        }
    }

    class ARC_TEXT_API Rope
    {
    public:
        Rope() = default;

        static Rope FromUtf8(std::string_view text);
        // Benchmark and tests: an explicit leaf target, clamped to [kRopeMinLeafTarget, kRopeMaxLeafTarget].
        static Rope FromUtf8(std::string_view text, std::uint32_t leafTarget);

        std::uint64_t Size() const;
        std::uint32_t LineCount() const;   // newlines + 1
        TextSummary Summary() const;

        Point OffsetToPoint(ByteOffset offset) const;   // offset clamped to Size()
        ByteOffset PointToOffset(Point p) const;        // row clamped to the last row, col to that row's length
        ByteOffset LineStart(std::uint32_t row) const;  // row clamped
        ByteOffset LineEnd(std::uint32_t row) const;    // the row's end, '\n' excluded; row clamped
        [[nodiscard]] std::uint32_t LineLength(std::uint32_t row) const { return static_cast<std::uint32_t>(LineEnd(row) - LineStart(row)); }
        [[nodiscard]] char ByteAt(ByteOffset offset) const;   // '\0' when offset >= Size()

        Rope Replace(ByteRange range, std::string_view text) const;   // range clamped to [0, Size()]
        [[nodiscard]] Rope Slice(ByteRange range) const;
        [[nodiscard]] Rope Append(std::string_view text) const { return Replace({ Size(), Size() }, text); }

        void CopyTo(ByteRange range, std::string& out) const;   // REPLACES out with the bytes in range (clamped)
        std::string ToString() const;
        [[nodiscard]] std::string Substr(ByteRange range) const
        {
            std::string s;
            CopyTo(range, s);
            return s;
        }

        template <class F> void ForEachChunk(ByteRange range, F&& f) const;        // f(std::string_view)
        template <class F> void ForEachChunkWhile(ByteRange range, F&& f) const;   // bool f(std::string_view); false stops

        [[nodiscard]] std::uint32_t LeafTarget() const noexcept { return m_leafTarget; }
        [[nodiscard]] std::uint32_t Height() const noexcept;
        [[nodiscard]] std::size_t LeafCount() const;
        [[nodiscard]] std::size_t NodeCount() const;
        [[nodiscard]] std::uint64_t HeapBytes() const;     // node structs + leaf and child-vector capacity
        [[nodiscard]] std::string CheckInvariants() const; // "" when every shape and summary rule holds
        [[nodiscard]] bool SharesRootWith(const Rope& other) const noexcept { return m_root.get() == other.m_root.get(); }

    private:
        Rope(Detail::NodeRef root, std::uint32_t leafTarget) : m_root(std::move(root)), m_leafTarget(leafTarget) {}

        Detail::NodeRef m_root;   // null = empty
        std::uint32_t   m_leafTarget = kRopeLeafTarget;
    };

    struct RopeSnapshot
    {
        Rope rope;
        std::uint64_t version = 0;
    };

    template <class F>
    void Rope::ForEachChunk(ByteRange range, F&& f) const
    {
        auto adapter = [&f](std::string_view chunk) {
            f(chunk);
            return true;
        };
        if (m_root) Detail::VisitChunks(*m_root, 0, range.begin, std::min<ByteOffset>(range.end, Size()), adapter);
    }

    template <class F>
    void Rope::ForEachChunkWhile(ByteRange range, F&& f) const
    {
        auto adapter = [&f](std::string_view chunk) { return static_cast<bool>(f(chunk)); };
        if (m_root) Detail::VisitChunks(*m_root, 0, range.begin, std::min<ByteOffset>(range.end, Size()), adapter);
    }
}
