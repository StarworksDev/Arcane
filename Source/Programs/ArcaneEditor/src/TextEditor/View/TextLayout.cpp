#include "TextEditor/View/TextLayout.hpp"

#include <Arcane/Text/Core/Graphemes.hpp>
#include <Arcane/Text/Core/Utf8.hpp>

#include <algorithm>
#include <cmath>

namespace Arcane::Editor
{
    void WalkClusters(std::string_view text, std::uint32_t base, float startX, const GlyphAdvances& g,
                      std::uint32_t tabSize, const std::function<bool(const LayoutCluster&)>& fn)
    {
        const float tabStop = g.SpaceAdvance() * static_cast<float>(std::max<std::uint32_t>(tabSize, 1));
        std::size_t i = 0;
        float x = startX;
        while (i < text.size())
        {
            const std::size_t next = std::min(text.size(), std::max(i + 1, Text::NextGraphemeBoundary(text, i)));
            LayoutCluster c;
            c.byte = base + static_cast<std::uint32_t>(i);
            c.length = static_cast<std::uint32_t>(next - i);
            c.x = x;
            const Text::Utf8::Unit d = Text::Utf8::DecodeAt(text, i);
            if (!d.valid || d.cp < 0x20 || d.cp == 0x7F)
            {
                if (d.valid && d.cp == U'\t')
                {
                    c.kind = ClusterKind::Tab;
                    c.width = tabStop - std::fmod(x, tabStop);
                    if (c.width < g.SpaceAdvance() * 0.5f)   // float drift just short of a stop
                        c.width += tabStop;
                }
                else
                {
                    c.kind = ClusterKind::HexBox;
                    c.width = g.HexBoxAdvance();
                }
            }
            else
            {
                c.kind = ClusterKind::Text;
                float w = 0.0f;
                for (std::size_t j = i; j < next;)
                {
                    const Text::Utf8::Unit dj = Text::Utf8::DecodeAt(text, j);
                    w += dj.valid ? g.Advance(dj.cp) : g.HexBoxAdvance();
                    j += std::max<std::size_t>(1, dj.length);
                }
                c.width = w;
            }
            if (!fn(c))
                return;
            x += c.width;
            i = next;
        }
    }

    LineLayout BuildLineLayout(std::string_view line, const GlyphAdvances& g, std::uint32_t tabSize)
    {
        LineLayout L;
        L.bytes = static_cast<std::uint32_t>(line.size());
        L.checkpoints.push_back({ 0, 0.0f });
        std::uint32_t n = 0;
        WalkClusters(line, 0, 0.0f, g, tabSize, [&](const LayoutCluster& c)
        {
            if (n > 0 && n % kLayoutCheckpointStride == 0)
                L.checkpoints.push_back({ c.byte, c.x });
            ++n;
            L.width = c.x + c.width;
            return true;
        });
        return L;
    }

    LineCursor::LineCursor(const Text::Rope& rope, std::uint32_t row, const LineLayout& layout,
                           const GlyphAdvances& glyphs, std::uint32_t tabSize)
        : m_rope(rope), m_layout(layout), m_glyphs(glyphs), m_tab(tabSize), m_lineStart(rope.LineStart(row))
    {
    }

    std::string_view LineCursor::Window(std::size_t k)
    {
        const std::uint32_t from = m_layout.checkpoints[k].byte;
        const std::uint32_t to = k + 1 < m_layout.checkpoints.size() ? m_layout.checkpoints[k + 1].byte : m_layout.bytes;
        m_scratch.clear();
        m_rope.CopyTo(Text::ByteRange{ m_lineStart + from, m_lineStart + to }, m_scratch);
        return m_scratch;
    }

    float LineCursor::XForColumn(std::uint32_t col)
    {
        if (col >= m_layout.bytes)
            return m_layout.width;
        const auto& cps = m_layout.checkpoints;
        const auto it = std::upper_bound(cps.begin(), cps.end(), col,
                                         [](std::uint32_t c, const LineLayout::Checkpoint& p) { return c < p.byte; });
        const std::size_t k = static_cast<std::size_t>(it - cps.begin()) - 1;
        float result = cps[k].x;
        WalkClusters(Window(k), cps[k].byte, cps[k].x, m_glyphs, m_tab, [&](const LayoutCluster& c)
        {
            if (c.byte + c.length > col) { result = c.x; return false; }
            result = c.x + c.width;
            return true;
        });
        return result;
    }

    std::uint32_t LineCursor::ColumnForX(float x)
    {
        if (x <= 0.0f)
            return 0;
        if (x >= m_layout.width)
            return m_layout.bytes;
        const auto& cps = m_layout.checkpoints;
        const auto it = std::upper_bound(cps.begin(), cps.end(), x,
                                         [](float v, const LineLayout::Checkpoint& p) { return v < p.x; });
        const std::size_t k = static_cast<std::size_t>(it - cps.begin()) - 1;
        std::uint32_t result = k + 1 < cps.size() ? cps[k + 1].byte : m_layout.bytes;
        WalkClusters(Window(k), cps[k].byte, cps[k].x, m_glyphs, m_tab, [&](const LayoutCluster& c)
        {
            if (x < c.x + c.width)
            {
                result = x < c.x + c.width * 0.5f ? c.byte : c.byte + c.length;
                return false;
            }
            return true;
        });
        return result;
    }

    void LineCursor::ForEachVisible(float x0, float x1, const std::function<void(const LayoutCluster&, std::string_view)>& fn)
    {
        if (m_layout.bytes == 0)
            return;
        const auto& cps = m_layout.checkpoints;
        const auto it = std::upper_bound(cps.begin(), cps.end(), x0,
                                         [](float v, const LineLayout::Checkpoint& p) { return v < p.x; });
        std::size_t k = it == cps.begin() ? 0 : static_cast<std::size_t>(it - cps.begin()) - 1;
        for (; k < cps.size(); ++k)
        {
            if (cps[k].x >= x1)
                break;
            const std::string_view w = Window(k);
            const std::uint32_t windowStart = cps[k].byte;
            bool past = false;
            WalkClusters(w, windowStart, cps[k].x, m_glyphs, m_tab, [&](const LayoutCluster& c)
            {
                if (c.x >= x1) { past = true; return false; }
                if (c.x + c.width > x0)
                    fn(c, w.substr(c.byte - windowStart, c.length));
                return true;
            });
            if (past)
                break;
        }
    }

    void LineLayoutCache::Sync(const Text::TextBuffer& buffer, std::uint64_t glyphGeneration, std::uint32_t tabSize)
    {
        if (!m_synced || glyphGeneration != m_glyphs || tabSize != m_tab)
        {
            m_rows.clear();
            m_glyphs = glyphGeneration;
            m_tab = tabSize;
            m_version = buffer.Version();
            m_synced = true;
            return;
        }
        if (buffer.Version() == m_version)
            return;
        if (!buffer.EditLogCovers(m_version))
        {
            m_rows.clear();   // the log no longer reaches back this far: rebuild what is drawn
            m_version = buffer.Version();
            return;
        }
        for (const Text::EditLogEntry& e : buffer.EditsSince(m_version))
        {
            std::unordered_map<std::uint32_t, LineLayout> next;
            next.reserve(m_rows.size());
            for (auto& [row, layout] : m_rows)
            {
                if (row < e.firstRow)
                    next.emplace(row, std::move(layout));
                else if (row > e.lastRowBefore)
                    next.emplace(static_cast<std::uint32_t>(static_cast<std::int64_t>(row) + e.rowDelta), std::move(layout));
            }
            m_rows = std::move(next);
        }
        m_version = buffer.Version();
    }

    const LineLayout& LineLayoutCache::Get(const Text::Rope& rope, std::uint32_t row, const GlyphAdvances& glyphs)
    {
        if (const auto it = m_rows.find(row); it != m_rows.end())
            return it->second;
        m_scratch.clear();
        rope.CopyTo(Text::ByteRange{ rope.LineStart(row), rope.LineEnd(row) }, m_scratch);
        return m_rows.emplace(row, BuildLineLayout(m_scratch, glyphs, m_tab)).first->second;
    }

    float GutterWidth(std::uint32_t lineCount, float digitAdvance, TextLineNumbers mode)
    {
        if (mode == TextLineNumbers::Off)
            return digitAdvance;
        std::uint32_t digits = 1;
        for (std::uint32_t n = lineCount; n >= 10; n /= 10)
            ++digits;
        return static_cast<float>(std::max<std::uint32_t>(digits, 3) + 2) * digitAdvance;
    }

    std::optional<std::uint32_t> GutterNumber(std::uint32_t row, std::uint32_t cursorRow, TextLineNumbers mode)
    {
        const std::uint32_t distance = row > cursorRow ? row - cursorRow : cursorRow - row;
        switch (mode)
        {
        case TextLineNumbers::Off:      return std::nullopt;
        case TextLineNumbers::Absolute: return row + 1;
        case TextLineNumbers::Relative: return distance;
        case TextLineNumbers::Hybrid:   return row == cursorRow ? row + 1 : distance;
        }
        return std::nullopt;
    }

    DisplayRowRange VisibleDisplayRows(float scrollY, float viewHeight, float lineHeight, std::uint32_t count)
    {
        if (lineHeight <= 0.0f || count == 0)
            return {};
        const auto clampRow = [&](double v) { return static_cast<std::uint32_t>(std::clamp(v, 0.0, static_cast<double>(count))); };
        DisplayRowRange r;
        r.first = clampRow(std::floor(scrollY / lineHeight));
        r.last = clampRow(std::ceil((scrollY + viewHeight) / lineHeight) + 1.0);
        return r;
    }
}
