#include <Arcane/Text/Syntax/StyleLine.hpp>

#include <algorithm>

namespace Arcane::Text
{
    namespace
    {
        void Push(std::vector<StyledSpan>& out, std::uint32_t begin, std::uint32_t end, const ScopeStyle& style)
        {
            if (begin >= end) return;
            if (!out.empty() && out.back().end == begin && out.back().style == style)
            {
                out.back().end = end;
                return;
            }
            out.push_back({ begin, end, style });
        }
    }

    void StyleLine(std::uint32_t lineBytes, const LineTokens* tokens, ScopeMap& styles, std::vector<StyledSpan>& out)
    {
        out.clear();
        if (lineBytes == 0) return;
        if (!tokens || tokens->runs.empty())
        {
            Push(out, 0, lineBytes, ScopeStyle{});
            return;
        }
        const std::uint32_t covered = tokens->partial ? std::min(tokens->resumeAt, lineBytes) : lineBytes;
        Push(out, 0, std::min(tokens->runs.front().byteStart, covered), ScopeStyle{});
        for (std::size_t i = 0; i < tokens->runs.size(); ++i)
        {
            const std::uint32_t b = std::min(tokens->runs[i].byteStart, covered);
            const std::uint32_t e = i + 1 < tokens->runs.size() ? std::min(tokens->runs[i + 1].byteStart, covered) : covered;
            Push(out, b, e, styles.Style(tokens->runs[i].scope));
        }
        Push(out, covered, lineBytes, ScopeStyle{});
    }
}
