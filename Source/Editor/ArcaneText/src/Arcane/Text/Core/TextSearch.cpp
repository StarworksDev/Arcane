#include <Arcane/Text/Core/TextSearch.hpp>

#include <algorithm>
#include <cctype>
#include <format>

namespace Arcane::Text::TextSearch
{
    namespace
    {
        bool HexIsLineBreak(std::string_view digits)
        {
            if (digits.empty()) return false;
            unsigned value = 0;
            for (const char c : digits)
            {
                const int d = (c >= '0' && c <= '9') ? c - '0'
                            : (c >= 'a' && c <= 'f') ? c - 'a' + 10
                            : (c >= 'A' && c <= 'F') ? c - 'A' + 10 : -1;
                if (d < 0) return false;
                value = value * 16 + static_cast<unsigned>(d);
                if (value > 0x10FFFF) return false;
            }
            return value == 0x0A || value == 0x0D;
        }
    }

    std::string EscapeLiteral(std::string_view text)
    {
        std::string out;
        out.reserve(text.size() * 2);
        for (const char c : text)
        {
            switch (c)
            {
            case '\\': case '^': case '$': case '.': case '|': case '?': case '*': case '+':
            case '(': case ')': case '[': case ']': case '{': case '}':
                out.push_back('\\');
                break;
            default:
                break;
            }
            out.push_back(c);
        }
        return out;
    }

    bool PatternNeedsMultiline(std::string_view p)
    {
        for (std::size_t i = 0; i < p.size(); ++i)
        {
            const char c = p[i];
            if (c == '\n' || c == '\r') return true;                 // a literal line break in the pattern
            if (c == '\\' && i + 1 < p.size())
            {
                const char e = p[i + 1];
                if (e == 'n' || e == 'r' || e == 'R' || e == 'v') return true;   // \v: PCRE2 vertical space includes LF
                if (e == 'x')
                {
                    if (i + 2 < p.size() && p[i + 2] == '{')
                    {
                        const std::size_t close = p.find('}', i + 3);
                        if (close != std::string_view::npos && HexIsLineBreak(p.substr(i + 3, close - (i + 3)))) return true;
                    }
                    else
                    {
                        std::size_t n = 0;
                        while (n < 2 && i + 2 + n < p.size() && std::isxdigit(static_cast<unsigned char>(p[i + 2 + n]))) ++n;
                        if (HexIsLineBreak(p.substr(i + 2, n))) return true;
                    }
                }
                if (e == 'c' && i + 2 < p.size())
                {
                    const char k = p[i + 2];
                    if (k == 'J' || k == 'j' || k == 'M' || k == 'm') return true;
                }
                if (e == '0' && (p.substr(i + 1, 3) == "012" || p.substr(i + 1, 3) == "015")) return true;
                ++i;   // the escaped character is consumed
                continue;
            }
            if (c == '(' && i + 1 < p.size() && p[i + 1] == '?')
            {
                for (std::size_t j = i + 2; j < p.size(); ++j)
                {
                    const char f = p[j];
                    if (f == 's') return true;                       // (?s) / (?is: -- dot matches a line break
                    if (f == '-' || f == ')' || f == ':') break;     // (?-s) turns it off; the flag list ended
                    if (!std::isalpha(static_cast<unsigned char>(f)) && f != '^') break;
                }
            }
        }
        return false;
    }

    std::string WordClass(std::string_view wordChars)
    {
        const std::string_view chars = wordChars.empty() ? std::string_view("A-Za-z0-9_") : wordChars;
        return "(?:[" + std::string(chars) + "]|[\\p{L}\\p{N}])";   // each branch one character: a valid lookbehind
    }

    std::vector<ByteRange> NormalizeScope(std::vector<ByteRange> scope)
    {
        std::erase_if(scope, [](const ByteRange& r) { return r.end <= r.begin; });
        std::sort(scope.begin(), scope.end(), [](const ByteRange& a, const ByteRange& b) { return a.begin < b.begin; });
        std::vector<ByteRange> out;
        for (const ByteRange& r : scope)
        {
            if (!out.empty() && r.begin <= out.back().end) out.back().end = std::max(out.back().end, r.end);
            else out.push_back(r);
        }
        return out;
    }

    CompiledQuery Compile(const SearchQuery& q, std::string_view wordChars)
    {
        CompiledQuery out;
        out.scope = NormalizeScope(q.scope);
        if (q.text.empty()) return out;                              // empty: invalid, no error to show
        std::string body = q.regex ? q.text : EscapeLiteral(q.text);
        out.multiline = q.forceMultiline || PatternNeedsMultiline(body);
        if (q.wholeWord)
        {
            const std::string k = WordClass(wordChars);
            body = "(?<!" + k + ")(?:" + body + ")(?!" + k + ")";
        }
        RegexOptions options = RegexOptions::None;
        if (!q.caseSensitive) options = options | RegexOptions::Caseless;
        if (out.multiline) options = options | RegexOptions::Multiline;   // PCRE2_MULTILINE on the materialized copy
        auto compiled = Regex::Compile(body, options);
        out.pattern = std::move(body);
        if (compiled) out.regex = std::move(*compiled);
        else out.error = compiled.error().message.empty() ? std::string("invalid pattern") : compiled.error().message;
        return out;
    }
}

namespace Arcane::Text::TextSearch
{
    namespace
    {
        bool IsCancelled(const std::atomic<bool>* cancel) { return cancel && cancel->load(std::memory_order_relaxed); }

        std::string LimitMessage(std::uint32_t row)
        {
            return std::format("Search stopped: the pattern hit editor.text.regexMatchLimit / regexDepthLimit on line {}.", row + 1);
        }

        // A LimitHit or an Error from MatchScratch::Match, as the search status and its message.
        SearchStatus Stopped(MatchStatus r, std::uint32_t row, std::string* message)
        {
            if (r == MatchStatus::LimitHit)
            {
                if (message) *message = LimitMessage(row);
                return SearchStatus::MatchLimitHit;
            }
            if (message) *message = "Search stopped: the regex engine reported an error.";
            return SearchStatus::InvalidPattern;
        }

        enum class Flow : std::uint8_t { Continue, PastEnd, Stopped };
        using FlowFn = std::function<Flow(const SearchHit&)>;

        struct LineScanner
        {
            LineScanner(const Rope& r, const CompiledQuery& q, const SearchLimits& l) : rope(r), query(q), limits(l), m(l.regex) {}
            const Rope& rope;
            const CompiledQuery& query;
            const SearchLimits& limits;
            std::string scratch;
            MatchScratch m;                                  // this thread's match data, context and JIT stack

            // Every match beginning on `row` (spec s4.2: the line is the subject; a line longer than
            // lineWindowBytes in windows). pcre2demo's loop throughout (rev-2 4.6): after an empty
            // match the next attempt at the same offset is NotEmptyAtStart, so nothing repeats and a
            // longer match there still counts. A window starts where the search stands, with
            // 4 x MaxLookbehind() bytes of context before it (whole word's lookbehind sees the real
            // neighbour); every window but the line's last is PartialHard, so a match that would run
            // past its end comes back Partial and the NEXT window starts at it (rev-2 4.1). Only a
            // match longer than a whole window is re-run without PartialHard and cut at the window's
            // end (spec s5.2's known limit).
            SearchStatus ScanRow(std::uint32_t row, const FlowFn& fn, Flow& flow, std::string* message)
            {
                const ByteOffset ls = rope.LineStart(row), le = rope.LineEnd(row);
                const std::uint64_t len = le - ls;
                const std::uint64_t window = limits.lineWindowBytes;
                const std::uint64_t lookbehind = std::uint64_t{ query.regex->MaxLookbehind() } * 4;   // characters -> UTF-8 bytes
                std::uint64_t pos = 0;           // line-relative: where the search stands
                bool afterEmpty = false;         // the last reported match was empty and ended at `pos`
                for (;;)
                {
                    const std::uint64_t ws = pos;
                    const bool last = window == 0 || len - ws <= window;           // the line's last (or only) window
                    const std::uint64_t we = last ? len : ws + window;
                    const std::uint64_t subjectStart = ws - std::min(ws, lookbehind);
                    scratch.clear();
                    rope.CopyTo({ ls + subjectStart, ls + we }, scratch);
                    std::size_t at = static_cast<std::size_t>(ws - subjectStart);
                    bool cut = false;                        // a match longer than this window: take it cut at `we`
                    std::optional<std::uint64_t> resume;     // a Partial: the next window starts at its begin
                    for (;;)
                    {
                        MatchFlags flags = MatchFlags::None;
                        if (subjectStart > 0) flags = flags | MatchFlags::NotBol;  // the subject does not start the line
                        if (!last) flags = flags | MatchFlags::NotEol;
                        if (!last && !cut) flags = flags | MatchFlags::PartialHard;
                        if (afterEmpty) flags = flags | MatchFlags::NotEmptyAtStart;
                        const MatchStatus r = m.Match(*query.regex, scratch, at, flags);
                        if (r == MatchStatus::NoMatch) break;
                        if (r == MatchStatus::LimitHit || r == MatchStatus::Error) return Stopped(r, row, message);
                        std::size_t mb = 0, me = 0;
                        m.Group(0, mb, me);
                        if (r == MatchStatus::Partial)
                        {
                            if (subjectStart + mb > ws)
                            {
                                resume = subjectStart + mb;
                                afterEmpty = afterEmpty && mb == at;    // still the offset an empty match ended at
                                break;
                            }
                            cut = true;                                // starts at the window's start: no window holds it
                            continue;                                  // the same offset again, without PartialHard
                        }
                        SearchHit hit;
                        hit.range = { ls + subjectStart + mb, ls + subjectStart + me };
                        hit.row = row;
                        hit.subject = scratch;
                        hit.subjectBase = ls + subjectStart;
                        hit.match = &m;
                        hit.captureCount = query.regex->CaptureCount();
                        flow = fn(hit);
                        if (flow != Flow::Continue) return SearchStatus::Complete;
                        afterEmpty = me == mb;
                        at = me;
                    }
                    if (resume)
                    {
                        pos = *resume;
                        continue;
                    }
                    if (last) return SearchStatus::Complete;
                    afterEmpty = afterEmpty && subjectStart + at == we;    // an empty match right at the window's end
                    pos = we;
                }
            }
        };

        SearchStatus ForEachLine(const RopeSnapshot& snapshot, const CompiledQuery& q, ByteRange window, const SearchLimits& limits,
                                 const std::atomic<bool>* cancel, const SearchHitFn& onHit, std::string* message)
        {
            const Rope& rope = snapshot.rope;
            const ByteOffset size = rope.Size();
            LineScanner scanner(rope, q, limits);
            bool stopped = false;
            const auto scanArea = [&](ByteRange area, const ByteRange* scope) -> SearchStatus
            {
                const std::uint32_t first = rope.OffsetToPoint(std::min<ByteOffset>(area.begin, size)).row;
                const std::uint32_t last = rope.OffsetToPoint(std::min<ByteOffset>(area.end, size)).row;
                for (std::uint32_t row = first;; ++row)
                {
                    if (IsCancelled(cancel)) return SearchStatus::Cancelled;
                    Flow flow = Flow::Continue;
                    const SearchStatus s = scanner.ScanRow(row, [&](const SearchHit& h) -> Flow
                    {
                        if (h.range.begin < area.begin) return Flow::Continue;
                        if (h.range.begin >= area.end) return Flow::PastEnd;
                        if (scope && (h.range.begin < scope->begin || h.range.end > scope->end)) return Flow::Continue;
                        return onHit(h) ? Flow::Continue : Flow::Stopped;
                    }, flow, message);
                    if (s != SearchStatus::Complete) return s;
                    if (flow == Flow::Stopped) { stopped = true; return SearchStatus::Complete; }
                    if (flow == Flow::PastEnd || row == last) break;
                }
                return SearchStatus::Complete;
            };
            if (q.scope.empty()) return scanArea(window, nullptr);
            for (const ByteRange& s : q.scope)
            {
                const ByteRange area{ std::max(window.begin, s.begin), std::min(window.end, s.end + 1) };
                if (area.begin >= area.end) continue;
                const SearchStatus status = scanArea(area, &s);
                if (status != SearchStatus::Complete || stopped) return status;
            }
            return SearchStatus::Complete;
        }

        // Spec s4.2: a pattern that can span lines gets the whole snapshot as one
        // contiguous subject. It runs on the worker (the find bar never calls it per
        // frame) and is refused above multilineMaxBytes, so a 400 MB log never
        // doubles its memory for a regex.
        SearchStatus ForEachMaterialized(const RopeSnapshot& snapshot, const CompiledQuery& q, ByteRange window,
                                         const SearchLimits& limits, const std::atomic<bool>* cancel, const SearchHitFn& onHit,
                                         std::string* message)
        {
            const Rope& rope = snapshot.rope;
            const std::uint64_t size = rope.Size();
            if (size > limits.multilineMaxBytes)
            {
                if (message)
                    *message = std::format("Multi-line search is limited to {} MB (editor.text.multilineSearchMaxMB); this file is {} MB.",
                                           limits.multilineMaxBytes >> 20, (size + (std::uint64_t{ 1 } << 20) - 1) >> 20);
                return SearchStatus::TooLargeForMultiline;
            }
            const std::string text = rope.ToString();
            MatchScratch m(limits.regex);
            std::size_t pos = static_cast<std::size_t>(std::min<ByteOffset>(window.begin, size));
            std::uint32_t row = rope.OffsetToPoint(pos).row;
            std::size_t counted = pos;                               // newlines counted up to here
            const auto rowAt = [&](std::size_t offset)
            {
                if (offset > counted)
                {
                    row += static_cast<std::uint32_t>(std::count(text.begin() + static_cast<std::ptrdiff_t>(counted),
                                                                 text.begin() + static_cast<std::ptrdiff_t>(offset), '\n'));
                    counted = offset;
                }
                return row;
            };
            bool afterEmpty = false;                                 // pcre2demo's loop (rev-2 4.6), as TE4-5's line path
            while (pos <= text.size())
            {
                if (IsCancelled(cancel)) return SearchStatus::Cancelled;
                const MatchStatus r = m.Match(*q.regex, text, pos, afterEmpty ? MatchFlags::NotEmptyAtStart : MatchFlags::None);
                if (r == MatchStatus::NoMatch) break;
                if (r == MatchStatus::LimitHit || r == MatchStatus::Error) return Stopped(r, rowAt(pos), message);
                std::size_t mb = 0, me = 0;
                m.Group(0, mb, me);
                if (mb >= window.end) break;
                const ByteRange range{ mb, me };
                bool inScope = q.scope.empty();
                for (const ByteRange& s : q.scope)
                    if (range.begin >= s.begin && range.end <= s.end) { inScope = true; break; }
                if (inScope)
                {
                    SearchHit hit;
                    hit.range = range;
                    hit.row = rowAt(mb);
                    hit.subject = text;
                    hit.subjectBase = 0;
                    hit.match = &m;
                    hit.captureCount = q.regex->CaptureCount();
                    if (!onHit(hit)) return SearchStatus::Complete;
                }
                afterEmpty = me == mb;
                pos = me;
            }
            return SearchStatus::Complete;
        }
    }

    SearchStatus ForEachMatch(const RopeSnapshot& snapshot, const CompiledQuery& query, ByteRange window,
                              const SearchLimits& limits, const std::atomic<bool>* cancel, const SearchHitFn& onHit, std::string* message)
    {
        if (!query.Valid())
        {
            if (message) *message = query.error;
            return query.error.empty() ? SearchStatus::EmptyQuery : SearchStatus::InvalidPattern;
        }
        if (window.begin >= window.end || window.begin > snapshot.rope.Size()) return SearchStatus::Complete;
        if (query.multiline)
            return ForEachMaterialized(snapshot, query, window, limits, cancel, onHit, message);
        return ForEachLine(snapshot, query, window, limits, cancel, onHit, message);
    }

    SearchResult Search(const RopeSnapshot& snapshot, const CompiledQuery& query, const SearchLimits& limits, const std::atomic<bool>* cancel)
    {
        SearchResult out;
        out.version = snapshot.version;
        bool capped = false;
        out.status = ForEachMatch(snapshot, query, { 0, snapshot.rope.Size() + 1 }, limits, cancel, [&](const SearchHit& h)
        {
            out.matches.push_back(h.range);
            if (limits.maxMatches != 0 && out.matches.size() >= limits.maxMatches) { capped = true; return false; }
            return true;
        }, &out.message);
        if (capped && out.status == SearchStatus::Complete)
        {
            out.status = SearchStatus::MaxMatchesHit;
            out.message = std::format("Stopped after {} matches.", limits.maxMatches);
        }
        return out;
    }

    SearchResult SearchRows(const RopeSnapshot& snapshot, const CompiledQuery& query, std::uint32_t firstRow, std::uint32_t lastRow,
                            const SearchLimits& limits)
    {
        SearchResult out;
        out.version = snapshot.version;
        if (query.Valid() && query.multiline) { out.status = SearchStatus::Deferred; return out; }
        const Rope& rope = snapshot.rope;
        const std::uint32_t last = std::min(lastRow, rope.LineCount() - 1);
        if (firstRow > last) return out;
        const ByteRange window{ rope.LineStart(firstRow), rope.LineEnd(last) + 1 };
        out.status = ForEachMatch(snapshot, query, window, limits, nullptr, [&](const SearchHit& h)
        {
            out.matches.push_back(h.range);
            return true;
        }, &out.message);
        return out;
    }

    std::optional<ByteRange> FindNext(const RopeSnapshot& snapshot, const CompiledQuery& query, ByteOffset from, bool forward, bool wrap,
                                      const SearchLimits& limits, SearchStatus* status, const std::atomic<bool>* cancel, std::string* message,
                                      bool notEmptyAtFrom)
    {
        SearchStatus local = SearchStatus::Complete;
        SearchStatus& st = status ? *status : local;
        const ByteOffset end = snapshot.rope.Size() + 1;
        from = std::min<ByteOffset>(from, end - 1);
        std::optional<ByteRange> found;
        const auto first = [&](ByteRange window)
        {
            st = ForEachMatch(snapshot, query, window, limits, cancel, [&](const SearchHit& h)
            {
                if (notEmptyAtFrom && h.range.begin == from && h.range.end == from) return true;   // the empty match we stand on
                found = h.range;
                return false;
            }, message);
        };
        const auto last = [&](ByteRange window)
        {
            st = ForEachMatch(snapshot, query, window, limits, cancel, [&](const SearchHit& h) { found = h.range; return true; }, message);
        };
        if (forward)
        {
            first({ from, end });
            if (!found && wrap && st == SearchStatus::Complete && from > 0) first({ 0, from });
        }
        else
        {
            last({ 0, from });
            if (!found && wrap && st == SearchStatus::Complete) last({ from, end });
        }
        return found;
    }
}
