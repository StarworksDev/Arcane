#include <Arcane/Text/Core/TextLayoutExtras.hpp>

#include <algorithm>
#include <charconv>

namespace Arcane::Text
{
    std::vector<WhitespaceMark> WhitespaceMarks(std::string_view line, WhitespaceMode mode, std::span<const ByteRange> selected)
    {
        std::vector<WhitespaceMark> out;
        if (mode == WhitespaceMode::None) return out;
        const auto isWs = [&](std::size_t i) { return i < line.size() && (line[i] == ' ' || line[i] == '\t'); };
        for (std::size_t i = 0; i < line.size(); ++i)
        {
            const char c = line[i];
            if (c != ' ' && c != '\t') continue;
            if (mode == WhitespaceMode::Boundary && c == ' ' && i > 0 && !isWs(i - 1) && i + 1 < line.size() && !isWs(i + 1)) continue;
            if (mode == WhitespaceMode::Selection
                && std::none_of(selected.begin(), selected.end(), [&](const ByteRange& r) { return i >= r.begin && i < r.end; }))
                continue;
            out.push_back({ static_cast<std::uint32_t>(i), c == '\t' ? WhitespaceKind::Tab : WhitespaceKind::Space });
        }
        return out;
    }

    std::optional<std::uint32_t> MeasureIndent(std::string_view line, std::uint32_t tabSize)
    {
        tabSize = std::max<std::uint32_t>(1, tabSize);
        std::uint32_t col = 0;
        for (const char c : line)
        {
            if (c == ' ') ++col;
            else if (c == '\t') col += tabSize - col % tabSize;
            else return col;
        }
        return std::nullopt;
    }

    std::vector<std::vector<std::uint32_t>> IndentGuideColumns(std::span<const std::optional<std::uint32_t>> indents,
                                                               std::optional<std::uint32_t> above, std::optional<std::uint32_t> below,
                                                               std::uint32_t indentSize)
    {
        indentSize = std::max<std::uint32_t>(1, indentSize);
        const std::size_t n = indents.size();
        std::vector<std::optional<std::uint32_t>> prev(n), next(n);
        std::optional<std::uint32_t> run = above;
        for (std::size_t i = 0; i < n; ++i) { if (indents[i]) run = indents[i]; prev[i] = run; }
        run = below;
        for (std::size_t i = n; i-- > 0;) { if (indents[i]) run = indents[i]; next[i] = run; }
        std::vector<std::vector<std::uint32_t>> out(n);
        for (std::size_t i = 0; i < n; ++i)
        {
            const std::uint32_t width = indents[i] ? *indents[i] : std::min(prev[i].value_or(0), next[i].value_or(0));
            for (std::uint32_t c = 0; c < width; c += indentSize) out[i].push_back(c);
        }
        return out;
    }

    std::vector<std::uint32_t> ParseRulers(std::string_view text)
    {
        std::vector<std::uint32_t> out;
        std::size_t i = 0;
        while (i < text.size())
        {
            const std::size_t comma = std::min(text.find(',', i), text.size());
            std::string_view tok = text.substr(i, comma - i);
            while (!tok.empty() && (tok.front() == ' ' || tok.front() == '\t')) tok.remove_prefix(1);
            while (!tok.empty() && (tok.back() == ' ' || tok.back() == '\t')) tok.remove_suffix(1);
            std::uint32_t v = 0;
            const auto [p, ec] = std::from_chars(tok.data(), tok.data() + tok.size(), v);
            if (!tok.empty() && ec == std::errc{} && p == tok.data() + tok.size() && v > 0) out.push_back(v);
            i = comma + 1;
        }
        std::sort(out.begin(), out.end());
        out.erase(std::unique(out.begin(), out.end()), out.end());
        return out;
    }

    GutterColumns ComputeGutterColumns(float numbersWidth, float lineHeight)
    {
        GutterColumns g;
        g.markerX = 0.0f;
        g.markerW = lineHeight;
        g.numbersX = g.markerW;
        g.numbersW = std::max(0.0f, numbersWidth);
        g.foldX = g.numbersX + g.numbersW;
        g.foldW = lineHeight;
        g.total = g.foldX + g.foldW;
        return g;
    }
}
