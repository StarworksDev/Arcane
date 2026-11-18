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

        // A LimitHit or an Error from MatchScratch::Match, as the search status and its message. The
        // pattern compiled, so an Error (PCRE2_ERROR_NOMEMORY and kin) is the engine's: never InvalidPattern.
        SearchStatus Stopped(MatchStatus r, const MatchScratch& m, std::uint32_t row, std::string* message)
        {
            if (r == MatchStatus::LimitHit)
            {
                if (message) *message = LimitMessage(row);
                return SearchStatus::MatchLimitHit;
            }
            if (message) *message = std::format("Search stopped on line {}: the regex engine failed ({}).", row + 1, m.LastErrorMessage());
            return SearchStatus::EngineError;
        }

        constexpr bool IsContinuation(char c) { return (static_cast<unsigned char>(c) & 0xC0) == 0x80; }

        enum class Flow : std::uint8_t { Continue, PastEnd, Stopped };
        using FlowFn = std::function<Flow(const SearchHit&)>;

        struct LineScanner
        {
            LineScanner(const Rope& r, const CompiledQuery& q, const SearchLimits& l, const std::atomic<bool>* c)
                : rope(r), query(q), limits(l), cancel(c), m(l.regex) {}
            const Rope& rope;
            const CompiledQuery& query;
            const SearchLimits& limits;
            const std::atomic<bool>* cancel;
            std::string scratch;
            MatchScratch m;                                  // this thread's match data, context and JIT stack

            // Every match beginning on `row` at or after line-relative `from`, with the subject ending at
            // line-relative `to` (an in-selection range ends there, so a match never runs past it; `to` short
            // of the line's end is NotEol). Spec s4.2: the line is the subject; a line longer than
            // lineWindowBytes goes in windows. pcre2demo's loop throughout (rev-2 4.6): after an empty
            // match the next attempt at the same offset is NotEmptyAtStart, so nothing repeats and a
            // longer match there still counts. A window [ws, we) starts where the search stands, with
            // 4 x MaxLookbehind() bytes of context before it (whole word's lookbehind sees the real
            // neighbour); `we` snaps back (at most 3 bytes, never to ws) to a code point's start, since
            // PCRE2's invalid-UTF fragmenting drops a hard partial that ends inside a code point. Every
            // window but the last is PartialHard (rev-2 4.1); a Partial at P is handled by where P lies:
            //  - second half: the window stops there and the NEXT window starts at P;
            //  - first half: the window's rest runs WITHOUT PartialHard from P, reporting only matches
            //    that start before mid = ws + span/2; the next window starts at max(mid, the last
            //    reported end). Partial mode turns off PCRE2's required-character and minimum-length
            //    fast fails, so staying in it after a cut would make a.*z over a long line quadratic.
            // Windows overlap at most half, so the work stays linear (<= 2x the line), and every match
            // no longer than half a window (less the <= 3-byte snaps) is exact. Spec s5.2's known limit,
            // bounded: a longer match starting in a window's first half can be cut at `we`, missed, or
            // replaced by a shorter alternative that fits; a lookahead that reaches `we` there sees the
            // window's end, not the line's.
            SearchStatus ScanRow(std::uint32_t row, std::uint64_t from, std::uint64_t to, const FlowFn& fn, Flow& flow, std::string* message)
            {
                const ByteOffset ls = rope.LineStart(row);
                const std::uint64_t lineLen = rope.LineEnd(row) - ls;
                const std::uint64_t len = std::min(to, lineLen);
                const bool lineEnds = len == lineLen;                         // the subject's end is the line's end
                const std::uint64_t window = limits.lineWindowBytes;
                const std::uint64_t lookbehind = std::uint64_t{ query.regex->MaxLookbehind() } * 4;   // characters -> UTF-8 bytes
                std::uint64_t pos = std::min(from, len);   // line-relative: where the search stands
                bool afterEmpty = false;                    // the last reported match was empty and ended at `pos`
                for (;;)
                {
                    if (IsCancelled(cancel)) return SearchStatus::Cancelled;     // per window: a huge line stops promptly
                    const std::uint64_t ws = pos;
                    const bool last = window == 0 || len - ws <= window;           // the line's last (or only) window
                    const std::uint64_t subjectStart = ws - std::min(ws, lookbehind);
                    scratch.clear();
                    std::uint64_t we = len;
                    // Snaps a line-relative offset in (ws, we] back to a code point's start (<= 3 bytes, never to ws).
                    const auto snap = [&](std::uint64_t q0)
                    {
                        for (std::uint64_t q = q0; q + 3 >= q0 && q > ws; --q)
                            if (!IsContinuation(scratch[static_cast<std::size_t>(q - subjectStart)])) return q;
                        return q0;
                    };
                    if (last) rope.CopyTo({ ls + subjectStart, ls + len }, scratch);
                    else
                    {
                        rope.CopyTo({ ls + subjectStart, ls + ws + window + 1 }, scratch);   // < len: the byte at the end exists
                        we = snap(ws + window);
                        scratch.resize(static_cast<std::size_t>(we - subjectStart));
                    }
                    const std::uint64_t span = we - ws;
                    const std::uint64_t mid = last ? we : std::max(snap(ws + span / 2), ws + 1);
                    std::size_t at = static_cast<std::size_t>(ws - subjectStart);
                    std::optional<std::uint64_t> resume;     // a second-half Partial: the next window starts at its begin
                    bool cut = false;                        // a first-half Partial: the rest runs without PartialHard
                    std::uint64_t reportedEnd = ws;          // the end of the last match reported in this window
                    for (;;)
                    {
                        MatchFlags flags = MatchFlags::None;
                        if (subjectStart > 0) flags = flags | MatchFlags::NotBol;  // the subject does not start the line
                        if (!last || !lineEnds) flags = flags | MatchFlags::NotEol;
                        if (!last && !cut) flags = flags | MatchFlags::PartialHard;
                        if (afterEmpty) flags = flags | MatchFlags::NotEmptyAtStart;
                        const MatchStatus r = m.Match(*query.regex, scratch, at, flags);
                        if (r == MatchStatus::NoMatch) break;
                        if (r == MatchStatus::LimitHit || r == MatchStatus::Error) return Stopped(r, m, row, message);
                        std::size_t mb = 0, me = 0;
                        (void)m.Group(0, mb, me);            // group 0 is always set on a Match or a Partial
                        if (r == MatchStatus::Partial)
                        {
                            const std::uint64_t p = subjectStart + mb;
                            if (2 * (p - ws) >= span)        // second half (so p > ws): the next window holds it
                            {
                                resume = p;
                                afterEmpty = afterEmpty && mb == at;    // still the offset an empty match ended at
                                break;
                            }
                            cut = true;                      // first half: no complete match starts before p
                            afterEmpty = afterEmpty && mb == at;
                            at = mb;
                            continue;
                        }
                        if (cut && subjectStart + mb >= mid) break;     // the next window reports it, whole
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
                        reportedEnd = subjectStart + me;
                    }
                    if (resume)
                    {
                        pos = *resume;
                        continue;
                    }
                    if (last) return SearchStatus::Complete;
                    const std::uint64_t next = cut ? std::max(mid, reportedEnd) : we;
                    afterEmpty = afterEmpty && subjectStart + at == next;  // an empty match right where the next window starts
                    pos = next;
                }
            }
        };

        SearchStatus ForEachLine(const RopeSnapshot& snapshot, const CompiledQuery& q, ByteRange window, const SearchLimits& limits,
                                 const std::atomic<bool>* cancel, const SearchHitFn& onHit, std::string* message)
        {
            const Rope& rope = snapshot.rope;
            const ByteOffset size = rope.Size();
            LineScanner scanner(rope, q, limits, cancel);
            bool stopped = false;
            const auto scanArea = [&](ByteRange area, const ByteRange* scope) -> SearchStatus
            {
                const std::uint32_t first = rope.OffsetToPoint(std::min<ByteOffset>(area.begin, size)).row;
                const std::uint32_t last = rope.OffsetToPoint(std::min<ByteOffset>(area.end - 1, size)).row;   // the area's last byte's row
                for (std::uint32_t row = first;; ++row)
                {
                    if (IsCancelled(cancel)) return SearchStatus::Cancelled;
                    Flow flow = Flow::Continue;
                    // The subject starts at the area's begin and ends at the scope's end (clipped, as the
                    // multi-line path does), so an overlapping match outside them never hides one inside.
                    const ByteOffset ls = rope.LineStart(row);
                    const std::uint64_t from = area.begin > ls ? area.begin - ls : 0;
                    const std::uint64_t to = !scope ? UINT64_MAX : scope->end > ls ? scope->end - ls : 0;
                    const SearchStatus s = scanner.ScanRow(row, from, to, [&](const SearchHit& h) -> Flow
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
                const auto fmt = [](std::uint64_t bytes)
                {
                    return bytes >= (std::uint64_t{ 1 } << 20) ? std::format("{:.1f} MB", static_cast<double>(bytes) / 1048576.0)
                                                              : std::format("{} bytes", bytes);
                };
                if (message)
                    *message = std::format("Multi-line search is limited to {} (editor.text.multilineSearchMaxMB); this file is {}.",
                                           fmt(limits.multilineMaxBytes), fmt(size));
                return SearchStatus::TooLargeForMultiline;
            }
            const std::string text = rope.ToString();
            MatchScratch m(limits.regex);
            std::uint32_t row = 0;
            std::size_t counted = 0;                                 // newlines counted up to here (rows only move forward)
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
            // One pass per normalized scope range (an empty scope is one range over the whole text), as the
            // line path does: the subject ends at the range's end so a match cannot run past the scope,
            // while lookbehind still sees the text before it.
            std::vector<ByteRange> areas = q.scope;
            if (areas.empty()) areas.push_back({ 0, size });
            for (const ByteRange& s : areas)
            {
                const std::size_t end = static_cast<std::size_t>(std::min<ByteOffset>(s.end, size));
                if (window.begin > end) continue;                    // the window starts past this range: an empty match at its end would lie before the window
                const std::string_view subject = std::string_view(text).substr(0, end);
                std::size_t pos = static_cast<std::size_t>(std::min<ByteOffset>(std::max<ByteOffset>(window.begin, s.begin), end));
                bool afterEmpty = false;                             // pcre2demo's loop (rev-2 4.6), as TE4-5's line path
                while (pos <= subject.size())
                {
                    if (IsCancelled(cancel)) return SearchStatus::Cancelled;
                    const MatchStatus r = m.Match(*q.regex, subject, pos, afterEmpty ? MatchFlags::NotEmptyAtStart : MatchFlags::None);
                    if (r == MatchStatus::NoMatch) break;
                    if (r == MatchStatus::LimitHit || r == MatchStatus::Error) return Stopped(r, m, rowAt(pos), message);
                    std::size_t mb = 0, me = 0;
                    (void)m.Group(0, mb, me);                        // group 0 is always set on a Match
                    if (mb >= window.end) return SearchStatus::Complete;
                    SearchHit hit;
                    hit.range = { mb, me };
                    hit.row = rowAt(mb);
                    hit.subject = subject;
                    hit.subjectBase = 0;
                    hit.match = &m;
                    hit.captureCount = q.regex->CaptureCount();
                    if (!onHit(hit)) return SearchStatus::Complete;
                    afterEmpty = me == mb;
                    pos = me;
                }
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
