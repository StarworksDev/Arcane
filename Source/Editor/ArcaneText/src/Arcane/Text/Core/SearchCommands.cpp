#include <Arcane/Text/Core/SearchCommands.hpp>

#include <algorithm>
#include <cctype>
#include <optional>

namespace Arcane::Text
{
    std::string ExpandReplacement(std::string_view rep, const SearchHit& hit, bool regex)
    {
        if (!regex) return std::string(rep);
        std::string out;
        // The pattern's group slots (rev-2 4.5), not GroupSlots() -- that is the highest group that
        // took part, + 1, so an unset group 10 would make "$10" read as "$1" + "0".
        const std::size_t groupCount = hit.match ? std::size_t{ hit.captureCount } + 1 : 0;
        const auto group = [&](std::size_t n)
        {
            std::size_t b = 0, e = 0;
            if (!hit.match || n >= groupCount || !hit.match->Group(static_cast<std::uint32_t>(n), b, e)) return;
            if (e < b || e > hit.subject.size()) return;
            out.append(hit.subject.substr(b, e - b));
        };
        for (std::size_t i = 0; i < rep.size(); ++i)
        {
            const char c = rep[i];
            if (c == '$' && i + 1 < rep.size())
            {
                const char d = rep[i + 1];
                if (d == '$') { out.push_back('$'); ++i; continue; }
                if (d == '{')
                {
                    const std::size_t close = rep.find('}', i + 2);
                    const std::string_view digits = close == std::string_view::npos ? std::string_view{} : rep.substr(i + 2, close - (i + 2));
                    if (!digits.empty() && std::all_of(digits.begin(), digits.end(), [](char x) { return std::isdigit(static_cast<unsigned char>(x)) != 0; }))
                    {
                        std::size_t n = 0;
                        for (const char x : digits) n = n * 10 + static_cast<std::size_t>(x - '0');
                        group(n);
                        i = close;
                        continue;
                    }
                }
                if (std::isdigit(static_cast<unsigned char>(d)))
                {
                    std::size_t n = static_cast<std::size_t>(d - '0');
                    std::size_t used = 1;
                    if (i + 2 < rep.size() && std::isdigit(static_cast<unsigned char>(rep[i + 2])))
                    {
                        const std::size_t two = n * 10 + static_cast<std::size_t>(rep[i + 2] - '0');
                        if (two < groupCount) { n = two; used = 2; }
                    }
                    group(n);
                    i += used;
                    continue;
                }
            }
            if (c == '\\' && i + 1 < rep.size())
            {
                const char d = rep[i + 1];
                if (d == 'n') { out.push_back('\n'); ++i; continue; }
                if (d == 't') { out.push_back('\t'); ++i; continue; }
                if (d == '\\') { out.push_back('\\'); ++i; continue; }
            }
            out.push_back(c);
        }
        return out;
    }

    void AssignSelections(TextCommands& cmd, std::span<const ByteRange> ranges, std::size_t primary)
    {
        if (ranges.empty()) return;
        std::vector<Selection> out;
        out.reserve(ranges.size());
        for (const ByteRange& r : ranges) out.push_back(Selection{ 0, r.begin, r.end, std::nullopt });   // id 0: SetSelections allocates
        cmd.Buffer().BreakUndoGroup();                       // a selection change ends the typing group (TE1's motions do the same)
        cmd.SetSelections(std::move(out), primary);          // the primary gets the newest id; overlaps merge; clamped (TE1-14)
    }

    CursorGate CheckCursorCount(std::uint64_t count, std::uint32_t maxCursors) noexcept
    {
        if (count == 0) return CursorGate::Empty;
        return count > maxCursors ? CursorGate::NeedsConfirmation : CursorGate::Proceed;
    }

    namespace SearchCommands
    {
        void ReplaceAll(TextBuffer& buffer, SelectionSet& sels, std::vector<EditOp> ops)
        {
            if (ops.empty()) return;
            // pcre2demo's loop can report an empty match and then a longer one at the SAME offset
            // (x*|a on "a"); TE1's batch needs strictly increasing begins, so the two become one op.
            std::vector<EditOp> batch;
            batch.reserve(ops.size());
            for (EditOp& op : ops)
            {
                if (!batch.empty() && batch.back().range.begin == op.range.begin && batch.back().range.end == batch.back().range.begin)
                {
                    batch.back().range.end = op.range.end;
                    batch.back().text += op.text;
                    continue;
                }
                batch.push_back(std::move(op));
            }
            buffer.BreakUndoGroup();
            TextCommands(buffer, sels).EditAndMap(TransactionKind::Other, std::move(batch), Bias::Left, Bias::Left, Bias::Right);
            buffer.BreakUndoGroup();
        }

        bool ReplaceOne(TextBuffer& buffer, SelectionSet& sels, ByteRange match, std::string_view text)
        {
            if (match.begin > match.end || match.end > buffer.Text().Size()) return false;
            std::vector<EditOp> ops;
            ops.push_back(EditOp{ match, std::string(text) });
            buffer.BreakUndoGroup();
            TextCommands(buffer, sels).EditAndMap(TransactionKind::Other, std::move(ops), Bias::Right, Bias::Left, Bias::Right);
            buffer.BreakUndoGroup();
            return true;
        }

        void SelectRanges(TextCommands& cmd, std::span<const ByteRange> ranges, ByteOffset focus)
        {
            if (ranges.empty()) return;
            std::size_t primary = ranges.size() - 1;
            for (std::size_t i = 0; i < ranges.size(); ++i)
                if (ranges[i].begin >= focus) { primary = i; break; }
            AssignSelections(cmd, ranges, primary);
        }
    }
}
