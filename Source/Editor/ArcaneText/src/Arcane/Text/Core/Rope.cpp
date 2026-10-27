#include <Arcane/Text/Core/Rope.hpp>

#include <Arcane/Text/Core/Utf8.hpp>

#include <cstring>
#include <iterator>
#include <span>

namespace Arcane::Text
{
    TextSummary Summarize(std::string_view bytes) noexcept
    {
        TextSummary s;
        s.bytes = bytes.size();
        std::size_t lineStart = 0;
        bool sawNewline = false;
        const char* const base = bytes.data();
        for (std::size_t at = 0; at < bytes.size();)
        {
            const void* hit = std::memchr(base + at, '\n', bytes.size() - at);
            if (!hit) break;
            const auto nl = static_cast<std::size_t>(static_cast<const char*>(hit) - base);
            const auto len = static_cast<std::uint32_t>(nl - lineStart);
            if (!sawNewline)
            {
                s.firstLineBytes = len;
                sawNewline = true;
            }
            s.longestLineBytes = std::max(s.longestLineBytes, len);
            ++s.newlines;
            lineStart = nl + 1;
            at = nl + 1;
        }
        s.lastLineBytes = static_cast<std::uint32_t>(bytes.size() - lineStart);
        if (!sawNewline) s.firstLineBytes = s.lastLineBytes;
        s.longestLineBytes = std::max(s.longestLineBytes, s.lastLineBytes);
        return s;
    }

    TextSummary Combine(const TextSummary& a, const TextSummary& b) noexcept
    {
        if (a.bytes == 0) return b;
        if (b.bytes == 0) return a;
        TextSummary s;
        s.bytes = a.bytes + b.bytes;
        s.newlines = a.newlines + b.newlines;
        s.firstLineBytes = a.newlines > 0 ? a.firstLineBytes : a.lastLineBytes + b.firstLineBytes;
        s.lastLineBytes = b.newlines > 0 ? b.lastLineBytes : a.lastLineBytes + b.lastLineBytes;
        s.longestLineBytes = std::max({ a.longestLineBytes, b.longestLineBytes, a.lastLineBytes + b.firstLineBytes });
        return s;
    }

    namespace Detail
    {
        void DestroyNode(const RopeNode* node) noexcept { delete node; }
    }

    namespace
    {
        using Detail::NodeRef;
        using Detail::RopeNode;

        NodeRef MakeLeaf(std::string bytes)
        {
            auto* n = new RopeNode;
            n->summary = Summarize(bytes);
            n->leaf = std::move(bytes);
            return NodeRef(n);
        }

        NodeRef MakeInternal(std::vector<NodeRef> children)
        {
            auto* n = new RopeNode;
            n->height = children.front()->height + 1;
            TextSummary s{};
            for (const NodeRef& c : children) s = Combine(s, c->summary);
            n->summary = s;
            n->children = std::move(children);
            return NodeRef(n);
        }

        bool IsOkChild(const RopeNode& n, std::uint32_t target) noexcept
        {
            return n.height == 0 ? n.leaf.size() >= target / 2 : n.children.size() >= kRopeMinChildren;
        }

        // The split position in [lo, hi] nearest `ideal` whose byte is not a UTF-8
        // continuation byte, searching +-3; the clamped ideal when none is. Every
        // candidate p is < s.size(), so s[p] exists.
        std::size_t ChooseSplit(std::string_view s, std::size_t lo, std::size_t hi, std::size_t ideal)
        {
            ideal = std::clamp(ideal, lo, hi);
            for (std::size_t d = 0; d <= 3; ++d)
            {
                if (ideal >= lo + d && !Utf8::IsContinuation(static_cast<unsigned char>(s[ideal - d]))) return ideal - d;
                if (ideal + d <= hi && !Utf8::IsContinuation(static_cast<unsigned char>(s[ideal + d]))) return ideal + d;
            }
            return ideal;
        }

        // Leaves of [target/2, target] bytes (one shorter leaf only when the whole
        // text is shorter than target/2), sizes spread evenly.
        std::vector<NodeRef> BuildLeaves(std::string_view text, std::uint32_t target)
        {
            std::vector<NodeRef> leaves;
            if (text.empty()) return leaves;
            leaves.reserve(text.size() / target + 1);
            std::size_t pos = 0;
            while (text.size() - pos > target)
            {
                const std::size_t remaining = text.size() - pos;
                const std::size_t pieces = (remaining + target - 1) / target;   // >= 2
                const std::size_t ideal = remaining / pieces;                    // in [target/2, target]
                const std::string_view rest = text.substr(pos);
                const std::size_t hi = std::min<std::size_t>(target, remaining - target / 2);
                const std::size_t cut = ChooseSplit(rest, target / 2, hi, ideal);
                leaves.push_back(MakeLeaf(std::string(rest.substr(0, cut))));
                pos += cut;
            }
            leaves.push_back(MakeLeaf(std::string(text.substr(pos))));
            return leaves;
        }

        // Groups one level into nodes of [min, max] children until one root remains.
        NodeRef BuildTree(std::vector<NodeRef> level)
        {
            if (level.empty()) return {};
            while (level.size() > 1)
            {
                const std::size_t n = level.size();
                const std::size_t groups = (n + kRopeMaxChildren - 1) / kRopeMaxChildren;
                std::vector<NodeRef> next;
                next.reserve(groups);
                std::size_t at = 0;
                for (std::size_t g = 0; g < groups; ++g)
                {
                    const std::size_t take = n / groups + (g < n % groups ? 1 : 0);
                    std::vector<NodeRef> kids(std::make_move_iterator(level.begin() + static_cast<std::ptrdiff_t>(at)),
                                              std::make_move_iterator(level.begin() + static_cast<std::ptrdiff_t>(at + take)));
                    next.push_back(MakeInternal(std::move(kids)));
                    at += take;
                }
                level = std::move(next);
            }
            return std::move(level.front());
        }

        std::vector<NodeRef> Join(std::span<const NodeRef> a, std::span<const NodeRef> b)
        {
            std::vector<NodeRef> all;
            all.reserve(a.size() + b.size());
            all.insert(all.end(), a.begin(), a.end());
            all.insert(all.end(), b.begin(), b.end());
            return all;
        }

        // Children of one height, 2 <= count <= 2 * kRopeMaxChildren.
        NodeRef MergeNodes(std::vector<NodeRef> all)
        {
            if (all.size() <= kRopeMaxChildren) return MakeInternal(std::move(all));
            const std::size_t split = std::min<std::size_t>(kRopeMaxChildren, all.size() - kRopeMinChildren);
            std::vector<NodeRef> right(std::make_move_iterator(all.begin() + static_cast<std::ptrdiff_t>(split)),
                                       std::make_move_iterator(all.end()));
            all.resize(split);
            std::vector<NodeRef> two;
            two.push_back(MakeInternal(std::move(all)));
            two.push_back(MakeInternal(std::move(right)));
            return MakeInternal(std::move(two));
        }

        NodeRef MergeLeaves(const RopeNode& a, const RopeNode& b, std::uint32_t target)
        {
            std::string both;
            both.reserve(a.leaf.size() + b.leaf.size());
            both.append(a.leaf).append(b.leaf);
            if (both.size() <= target) return MakeLeaf(std::move(both));
            const std::size_t lo = std::max<std::size_t>(target / 2, both.size() - target);
            const std::size_t hi = std::min<std::size_t>(target, both.size() - target / 2);
            const std::size_t cut = ChooseSplit(both, lo, hi, both.size() / 2);
            std::vector<NodeRef> two;
            two.push_back(MakeLeaf(both.substr(0, cut)));
            two.push_back(MakeLeaf(both.substr(cut)));
            return MakeInternal(std::move(two));
        }

        // Joins two balanced trees into one. The shorter tree merges along the
        // taller one's near edge, so the result keeps one leaf depth.
        NodeRef Concat(const NodeRef& a, const NodeRef& b, std::uint32_t target)
        {
            if (!a || a->summary.bytes == 0) return b;
            if (!b || b->summary.bytes == 0) return a;
            const std::uint32_t ha = a->height;
            const std::uint32_t hb = b->height;
            if (ha < hb)
            {
                const std::vector<NodeRef>& bc = b->children;
                if (ha + 1 == hb && IsOkChild(*a, target)) return MergeNodes(Join(std::span(&a, 1), bc));
                const NodeRef joined = Concat(a, bc.front(), target);
                const std::span<const NodeRef> rest(bc.begin() + 1, bc.end());
                if (joined->height + 1 == hb) return MergeNodes(Join(std::span(&joined, 1), rest));
                return MergeNodes(Join(joined->children, rest));
            }
            if (ha > hb)
            {
                const std::vector<NodeRef>& ac = a->children;
                if (hb + 1 == ha && IsOkChild(*b, target)) return MergeNodes(Join(ac, std::span(&b, 1)));
                const NodeRef joined = Concat(ac.back(), b, target);
                const std::span<const NodeRef> rest(ac.begin(), ac.end() - 1);
                if (joined->height + 1 == ha) return MergeNodes(Join(rest, std::span(&joined, 1)));
                return MergeNodes(Join(rest, joined->children));
            }
            if (IsOkChild(*a, target) && IsOkChild(*b, target))
            {
                std::vector<NodeRef> two{ a, b };
                return MakeInternal(std::move(two));
            }
            if (ha == 0) return MergeLeaves(*a, *b, target);
            return MergeNodes(Join(a->children, b->children));
        }

        // The tree of n's bytes [b, e) (relative to n), sharing every whole subtree.
        NodeRef SliceNode(const NodeRef& n, ByteOffset b, ByteOffset e, std::uint32_t target)
        {
            if (b >= e) return {};
            if (b == 0 && e == n->summary.bytes) return n;
            if (n->height == 0) return MakeLeaf(n->leaf.substr(static_cast<std::size_t>(b), static_cast<std::size_t>(e - b)));
            NodeRef acc;
            ByteOffset base = 0;
            for (const NodeRef& c : n->children)
            {
                const ByteOffset size = c->summary.bytes;
                const ByteOffset lo = std::max(b, base);
                const ByteOffset hi = std::min(e, base + size);
                if (lo < hi) acc = Concat(acc, SliceNode(c, lo - base, hi - base, target), target);
                base += size;
                if (base >= e) break;
            }
            return acc;
        }

        void CountNodes(const RopeNode& n, std::size_t& nodes, std::size_t& leaves, std::uint64_t& heap)
        {
            ++nodes;
            if (n.height == 0) ++leaves;
            heap += sizeof(RopeNode) + n.leaf.capacity() + n.children.capacity() * sizeof(NodeRef);
            for (const NodeRef& c : n.children) CountNodes(*c, nodes, leaves, heap);
        }

        void Check(const RopeNode& n, bool isRoot, std::uint32_t target, std::string& err)
        {
            if (!err.empty()) return;
            if (n.height == 0)
            {
                if (!n.children.empty()) err = "leaf with children";
                else if (n.leaf.size() > target) err = "leaf over target: " + std::to_string(n.leaf.size());
                else if (!isRoot && n.leaf.size() < target / 2) err = "leaf under half the target: " + std::to_string(n.leaf.size());
                else if (n.summary != Summarize(n.leaf)) err = "leaf summary differs from its bytes";
                return;
            }
            if (!n.leaf.empty())
            {
                err = "internal node holds bytes";
                return;
            }
            const std::size_t k = n.children.size();
            if (k > kRopeMaxChildren || k < (isRoot ? 2u : kRopeMinChildren))
            {
                err = "child count " + std::to_string(k) + " at height " + std::to_string(n.height);
                return;
            }
            TextSummary s{};
            for (const NodeRef& c : n.children)
            {
                if (c->height + 1 != n.height)
                {
                    err = "uneven leaf depth";
                    return;
                }
                Check(*c, false, target, err);
                s = Combine(s, c->summary);
            }
            if (err.empty() && s != n.summary) err = "internal summary differs at height " + std::to_string(n.height);
        }
    }

    Rope Rope::FromUtf8(std::string_view text) { return FromUtf8(text, kRopeLeafTarget); }

    Rope Rope::FromUtf8(std::string_view text, std::uint32_t leafTarget)
    {
        const std::uint32_t target = std::clamp(leafTarget, kRopeMinLeafTarget, kRopeMaxLeafTarget);
        return Rope(BuildTree(BuildLeaves(text, target)), target);
    }

    std::uint64_t Rope::Size() const { return m_root ? m_root->summary.bytes : 0; }
    std::uint32_t Rope::LineCount() const { return (m_root ? m_root->summary.newlines : 0) + 1; }
    TextSummary Rope::Summary() const { return m_root ? m_root->summary : TextSummary{}; }
    std::uint32_t Rope::Height() const noexcept { return m_root ? m_root->height : 0; }

    Point Rope::OffsetToPoint(ByteOffset offset) const
    {
        if (!m_root) return {};
        offset = std::min(offset, Size());
        std::uint32_t row = 0;
        std::uint64_t col = 0;   // bytes since the last '\n' before the position
        const RopeNode* n = m_root.get();
        while (n->height > 0)
        {
            const std::vector<NodeRef>& kids = n->children;
            std::size_t i = 0;
            for (; i + 1 < kids.size() && offset >= kids[i]->summary.bytes; ++i)
            {
                const TextSummary& s = kids[i]->summary;
                offset -= s.bytes;
                row += s.newlines;
                col = s.newlines > 0 ? s.lastLineBytes : col + s.bytes;
            }
            n = kids[i].get();
        }
        for (std::size_t i = 0; i < offset; ++i)
        {
            if (n->leaf[i] == '\n')
            {
                ++row;
                col = 0;
            }
            else
            {
                ++col;
            }
        }
        return { row, static_cast<std::uint32_t>(col) };
    }

    ByteOffset Rope::LineStart(std::uint32_t row) const
    {
        if (!m_root) return 0;
        std::uint32_t need = std::min(row, m_root->summary.newlines);   // the '\n' the row starts after
        if (need == 0) return 0;
        ByteOffset base = 0;
        const RopeNode* n = m_root.get();
        while (n->height > 0)
        {
            const std::vector<NodeRef>& kids = n->children;
            std::size_t i = 0;
            for (; i + 1 < kids.size() && kids[i]->summary.newlines < need; ++i)
            {
                need -= kids[i]->summary.newlines;
                base += kids[i]->summary.bytes;
            }
            n = kids[i].get();
        }
        std::size_t i = 0;
        for (std::uint32_t seen = 0; i < n->leaf.size(); ++i)
            if (n->leaf[i] == '\n' && ++seen == need) break;
        return base + i + 1;
    }

    ByteOffset Rope::LineEnd(std::uint32_t row) const
    {
        const std::uint32_t newlines = m_root ? m_root->summary.newlines : 0;
        if (row < newlines) return LineStart(row + 1) - 1;
        return Size();
    }

    ByteOffset Rope::PointToOffset(Point p) const
    {
        const ByteOffset start = LineStart(p.row);
        const ByteOffset end = LineEnd(std::min(p.row, LineCount() - 1));
        return std::min<ByteOffset>(start + p.col, end);
    }

    char Rope::ByteAt(ByteOffset offset) const
    {
        if (!m_root || offset >= Size()) return '\0';
        const RopeNode* n = m_root.get();
        while (n->height > 0)
        {
            const std::vector<NodeRef>& kids = n->children;
            std::size_t i = 0;
            for (; i + 1 < kids.size() && offset >= kids[i]->summary.bytes; ++i) offset -= kids[i]->summary.bytes;
            n = kids[i].get();
        }
        return n->leaf[static_cast<std::size_t>(offset)];
    }

    Rope Rope::Replace(ByteRange range, std::string_view text) const
    {
        const ByteOffset size = Size();
        const ByteOffset b = std::min(range.begin, size);
        const ByteOffset e = std::clamp(range.end, b, size);
        if (b == e && text.empty()) return *this;
        const NodeRef left = m_root ? SliceNode(m_root, 0, b, m_leafTarget) : NodeRef{};
        const NodeRef right = m_root ? SliceNode(m_root, e, size, m_leafTarget) : NodeRef{};
        const NodeRef mid = BuildTree(BuildLeaves(text, m_leafTarget));
        NodeRef root = Concat(Concat(left, mid, m_leafTarget), right, m_leafTarget);
        if (root && root->summary.bytes == 0) root = NodeRef{};
        return Rope(std::move(root), m_leafTarget);
    }

    Rope Rope::Slice(ByteRange range) const
    {
        const ByteOffset size = Size();
        const ByteOffset b = std::min(range.begin, size);
        const ByteOffset e = std::clamp(range.end, b, size);
        return Rope(m_root ? SliceNode(m_root, b, e, m_leafTarget) : NodeRef{}, m_leafTarget);
    }

    void Rope::CopyTo(ByteRange range, std::string& out) const
    {
        out.clear();
        const ByteOffset b = std::min(range.begin, Size());
        const ByteOffset e = std::clamp(range.end, b, Size());
        out.reserve(static_cast<std::size_t>(e - b));
        ForEachChunk({ b, e }, [&out](std::string_view chunk) { out.append(chunk); });
    }

    std::string Rope::ToString() const { return Substr({ 0, Size() }); }

    std::size_t Rope::LeafCount() const
    {
        std::size_t nodes = 0, leaves = 0;
        std::uint64_t heap = 0;
        if (m_root) CountNodes(*m_root, nodes, leaves, heap);
        return leaves;
    }

    std::size_t Rope::NodeCount() const
    {
        std::size_t nodes = 0, leaves = 0;
        std::uint64_t heap = 0;
        if (m_root) CountNodes(*m_root, nodes, leaves, heap);
        return nodes;
    }

    std::uint64_t Rope::HeapBytes() const
    {
        std::size_t nodes = 0, leaves = 0;
        std::uint64_t heap = 0;
        if (m_root) CountNodes(*m_root, nodes, leaves, heap);
        return heap;
    }

    std::string Rope::CheckInvariants() const
    {
        if (!m_root) return {};
        if (m_root->summary.bytes == 0) return "an empty rope must have no root";
        std::string err;
        Check(*m_root, true, m_leafTarget, err);
        return err;
    }
}
