#include <Arcane/Text/Syntax/Brackets.hpp>

#include <algorithm>
#include <iterator>
#include <string>
#include <vector>

namespace Arcane::Text
{
    namespace
    {
        // One row's KNOWN text: at most maxLineBytes of it (0 = all). Past the long-line cap a row's
        // tokens are one scope-0 run whose true scope is unknown (s3.5, ledger carry 594), so those bytes
        // are never brackets. `maxLineBytes` is meant to be the cap the tokens were made under (both are
        // editor.text.longLineMaxBytes); when it did not cut the row but the row's tokens say capped (a
        // smaller cap), the row is cut where its last run starts -- conservative: that run holds the
        // tail. Returns true when the row has bytes past `out`: unknown text no match may cross.
        bool LoadRow(const Rope& text, std::uint32_t row, const LineTokens* tokens, std::uint32_t maxLineBytes, std::string& out)
        {
            out.clear();
            const ByteOffset begin = text.LineStart(row);
            const ByteOffset lineEnd = text.LineEnd(row);
            ByteOffset end = lineEnd;
            if (maxLineBytes != 0 && end - begin > maxLineBytes)
                end = begin + maxLineBytes;
            else if (tokens && tokens->capped && !tokens->runs.empty())
                end = std::min<ByteOffset>(end, begin + tokens->runs.back().byteStart);
            text.CopyTo(ByteRange{ begin, end }, out);
            return end < lineEnd;
        }

        int PairOf(const GrammarRules& g, char c, bool& isOpen)
        {
            const auto& pairs = g.Brackets();
            for (std::size_t i = 0; i < pairs.size(); ++i)
            {
                if (pairs[i].first == c) { isOpen = true; return static_cast<int>(i); }
                if (pairs[i].second == c) { isOpen = false; return static_cast<int>(i); }
            }
            return -1;
        }
    }

    bool IsCodeAt(const LineTokens* tokens, std::uint32_t col) noexcept
    {
        if (!tokens || tokens->runs.empty()) return true;
        const auto it = std::upper_bound(tokens->runs.begin(), tokens->runs.end(), col,
                                         [](std::uint32_t c, const TokenRun& r) { return c < r.byteStart; });
        if (it == tokens->runs.begin()) return true;
        return (std::prev(it)->flags & (kRunString | kRunComment)) == 0;
    }

    std::optional<ByteOffset> FindMatchingBracket(const Rope& text, ByteOffset at, const GrammarRules& grammar,
                                                  const TokenLookup& tokens, std::uint32_t maxLines, std::uint32_t maxLineBytes)
    {
        if (at >= text.Size()) return std::nullopt;
        const Point p = text.OffsetToPoint(at);
        std::string line;
        const LineTokens* atTokens = tokens(p.row);
        const bool atRowCut = LoadRow(text, p.row, atTokens, maxLineBytes, line);
        if (p.col >= line.size()) return std::nullopt;   // past the row's end, or in its unknown tail
        bool isOpen = false;
        const int pair = PairOf(grammar, line[p.col], isOpen);
        if (pair < 0 || !IsCodeAt(atTokens, p.col)) return std::nullopt;
        const char open = grammar.Brackets()[static_cast<std::size_t>(pair)].first;
        const char close = grammar.Brackets()[static_cast<std::size_t>(pair)].second;
        const std::uint32_t lastRow = text.LineCount() - 1;
        int depth = 0;
        if (isOpen)
        {
            const std::uint32_t stop = maxLines == 0 ? lastRow : static_cast<std::uint32_t>(std::min<std::uint64_t>(lastRow, std::uint64_t{ p.row } + maxLines));
            for (std::uint32_t row = p.row; row <= stop; ++row)
            {
                const LineTokens* t = row == p.row ? atTokens : tokens(row);
                const bool cut = row == p.row ? atRowCut : LoadRow(text, row, t, maxLineBytes, line);
                for (std::size_t i = row == p.row ? p.col + 1 : 0; i < line.size(); ++i)
                {
                    if (line[i] != open && line[i] != close) continue;
                    if (!IsCodeAt(t, static_cast<std::uint32_t>(i))) continue;
                    if (line[i] == open) ++depth;
                    else if (depth == 0) return text.LineStart(row) + i;
                    else --depth;
                }
                if (cut) return std::nullopt;   // the rest of this row is unknown: never match across it
            }
            return std::nullopt;
        }
        const std::uint32_t stop = maxLines == 0 || p.row < maxLines ? 0 : p.row - maxLines;
        for (std::uint32_t row = p.row + 1; row-- > stop;)
        {
            const LineTokens* t = row == p.row ? atTokens : tokens(row);
            if (row != p.row && LoadRow(text, row, t, maxLineBytes, line))
                return std::nullopt;   // this row's unknown tail lies between: never match across it
            for (std::size_t i = row == p.row ? p.col : line.size(); i-- > 0;)
            {
                if (line[i] != open && line[i] != close) continue;
                if (!IsCodeAt(t, static_cast<std::uint32_t>(i))) continue;
                if (line[i] == close) ++depth;
                else if (depth == 0) return text.LineStart(row) + i;
                else --depth;
            }
        }
        return std::nullopt;
    }

    std::optional<BracketPair> FindEnclosingBrackets(const Rope& text, ByteOffset cursor, const GrammarRules& grammar,
                                                     const TokenLookup& tokens, std::uint32_t maxLines, std::uint32_t maxLineBytes)
    {
        if (grammar.Brackets().empty() || cursor == 0) return std::nullopt;
        const Point p = text.OffsetToPoint(std::min<ByteOffset>(cursor, text.Size()));
        const std::size_t types = grammar.Brackets().size();
        std::vector<int> depth(types, 0);
        // Dead memo: once a type-T open's forward scan finds no partner, every OUTER type-T open fails
        // too -- its window ends no later, and before reaching depth 0 it must first close the failed
        // open, which is that same failed scan. So the type is skipped from then on: results unchanged,
        // and the work is at most (#types + 1) forward scans (was one per depth-0 open: O(W^2)).
        std::vector<char> dead(types, 0);
        std::size_t live = types;
        std::string line;
        const std::uint32_t stop = maxLines == 0 || p.row < maxLines ? 0 : p.row - maxLines;
        for (std::uint32_t row = p.row + 1; row-- > stop;)
        {
            const LineTokens* t = tokens(row);
            const bool cut = LoadRow(text, row, t, maxLineBytes, line);
            // Unknown bytes between the cursor and any open bracket further back: no pair is known to
            // enclose the cursor (the cursor at or in a row's unknown tail -- a close at or after it would
            // be unknown text -- or a whole row's tail behind it).
            if (cut && (row != p.row || p.col >= line.size())) return std::nullopt;
            const std::size_t from = row == p.row ? std::min<std::size_t>(p.col, line.size()) : line.size();
            for (std::size_t i = from; i-- > 0;)
            {
                bool isOpen = false;
                const int pair = PairOf(grammar, line[i], isOpen);
                if (pair < 0 || !IsCodeAt(t, static_cast<std::uint32_t>(i))) continue;
                const std::size_t type = static_cast<std::size_t>(pair);
                if (dead[type]) continue;
                int& d = depth[type];
                if (!isOpen) { ++d; continue; }
                if (d > 0) { --d; continue; }
                const ByteOffset open = text.LineStart(row) + i;
                const auto close = FindMatchingBracket(text, open, grammar, tokens, maxLines, maxLineBytes);
                if (close && *close >= cursor) return BracketPair{ open, *close };
                if (!close)
                {
                    dead[type] = 1;
                    if (--live == 0) return std::nullopt;   // no type can enclose the cursor any more
                }
                // a partner before the cursor (unbalanced text): keep looking outward
            }
        }
        return std::nullopt;
    }
}
