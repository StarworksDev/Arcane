#include <Arcane/Text/Core/TextCommands.hpp>

#include <Arcane/Core/Constant.hpp>
#include <Arcane/Text/Core/Graphemes.hpp>
#include <Arcane/Text/Core/Utf8.hpp>

#include <algorithm>
#include <iterator>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace Arcane::Text
{
    namespace
    {
        Selection MapSelection(const EditShiftMap& map, Selection s, Bias cursorBias, Bias startBias, Bias endBias)
        {
            if (s.Empty())
            {
                s.anchor = s.head = map.Map(s.head, cursorBias);
                return s;
            }
            const ByteOffset start = map.Map(s.Start(), startBias);
            ByteOffset end = map.Map(s.End(), endBias);
            if (end < start) end = start;
            const bool reversed = s.Reversed();
            s.anchor = reversed ? end : start;
            s.head = reversed ? start : end;
            return s;
        }

        std::vector<EditShift> ShiftsOf(std::span<const EditOp> ops)
        {
            std::vector<EditShift> shifts;
            shifts.reserve(ops.size());
            for (const EditOp& op : ops) shifts.push_back({ op.range.begin, op.range.end, op.text.size() });
            return shifts;
        }

        std::string LineText(const Rope& t, std::uint32_t row) { return t.Substr({ t.LineStart(row), t.LineEnd(row) }); }

        std::size_t LeadingWhitespace(std::string_view line) noexcept
        {
            const std::size_t n = line.find_first_not_of(" \t");
            return n == std::string_view::npos ? line.size() : n;
        }

        bool IsBlankLine(std::string_view line) noexcept { return LeadingWhitespace(line) == line.size(); }

        std::string IndentUnit(const EditContext& c) { return c.insertSpaces ? std::string(std::max(c.tabSize, 1u), ' ') : std::string("\t"); }

        // Display column at the end of `prefix`: tabs to the next stop, one per grapheme.
        std::uint32_t ColumnInLine(std::string_view prefix, std::uint32_t tabSize) noexcept
        {
            const std::uint32_t tab = std::max(tabSize, 1u);
            std::uint32_t col = 0;
            for (std::size_t i = 0; i < prefix.size();)
            {
                if (prefix[i] == '\t') col = (col / tab + 1) * tab;
                else ++col;
                i = NextGraphemeBoundary(prefix, i);
            }
            return col;
        }

        ARC_CONSTANT("Unicode data: the non-ASCII code points that are never word characters (spaces, general punctuation, symbols, emoji) -- an approximation of not-\\p{L}\\p{N}, not a tunable")
        constexpr CodePointRange kNonWord[] = {
            { 0x00A1, 0x00A9 }, { 0x00AB, 0x00AC }, { 0x00AE, 0x00B1 }, { 0x00B4, 0x00B4 }, { 0x00B6, 0x00B8 },
            { 0x00BB, 0x00BB }, { 0x00BF, 0x00BF }, { 0x00D7, 0x00D7 }, { 0x00F7, 0x00F7 }, { 0x2010, 0x2027 },
            { 0x2030, 0x205E }, { 0x20A0, 0x20CF }, { 0x2190, 0x23FF }, { 0x2500, 0x27BF }, { 0x2E00, 0x2E7F },
            { 0x3001, 0x3003 }, { 0x3008, 0x3011 }, { 0x3014, 0x301F }, { 0xFE30, 0xFE4F }, { 0xFF01, 0xFF0F },
            { 0xFF1A, 0xFF20 }, { 0xFF3B, 0xFF40 }, { 0xFF5B, 0xFF65 }, { 0x1F000, 0x1FAFF },
        };

        ARC_CONSTANT("Unicode data: White_Space code points above ASCII -- a published property, not a tunable")
        constexpr CodePointRange kUnicodeSpace[] = {
            { 0x00A0, 0x00A0 }, { 0x1680, 0x1680 }, { 0x2000, 0x200A }, { 0x2028, 0x2029 }, { 0x202F, 0x202F },
            { 0x205F, 0x205F }, { 0x3000, 0x3000 },
        };

        bool InRanges(std::span<const CodePointRange> table, char32_t cp) noexcept
        {
            const auto it = std::upper_bound(table.begin(), table.end(), cp,
                                             [](char32_t v, const CodePointRange& r) { return v < r.lo; });
            return it != table.begin() && cp <= std::prev(it)->hi;
        }

        Utf8::Unit UnitAt(const Rope& t, ByteOffset at)
        {
            std::string buf;
            t.CopyTo({ at, std::min(t.Size(), at + 4) }, buf);
            return Utf8::DecodeAt(buf, 0);
        }

        std::uint32_t LeadingColumns(std::string_view prefix, std::uint32_t tab, std::size_t& graphemeEnd, std::uint32_t stopAt)
        {
            // Walks graphemes of prefix; stops before the first one whose end column would pass stopAt.
            std::uint32_t col = 0;
            std::size_t i = 0;
            while (i < prefix.size())
            {
                const std::uint32_t next = prefix[i] == '\t' ? (col / tab + 1) * tab : col + 1;
                if (next > stopAt) break;
                col = next;
                i = NextGraphemeBoundary(prefix, i);
            }
            graphemeEnd = i;
            return col;
        }

        struct RowSpan
        {
            std::uint32_t first = 0, last = 0;
        };

        // A non-empty selection that ends at column 0 of a later row does not cover that row.
        RowSpan RowsOf(const Rope& t, const Selection& s)
        {
            const Point a = t.OffsetToPoint(s.Start());
            const Point b = t.OffsetToPoint(s.End());
            std::uint32_t last = b.row;
            if (!s.Empty() && b.col == 0 && b.row > a.row) --last;
            return { a.row, last };
        }

        // Sorted row blocks. Overlapping spans always merge; touching ones too when mergeAdjacent.
        std::vector<RowSpan> MergedRows(const Rope& t, std::span<const Selection> sels, bool mergeAdjacent)
        {
            std::vector<RowSpan> out;
            for (const Selection& s : sels)
            {
                const RowSpan r = RowsOf(t, s);
                if (!out.empty() && r.first <= out.back().last + (mergeAdjacent ? 1u : 0u))
                {
                    out.back().last = std::max(out.back().last, r.last);
                    continue;
                }
                out.push_back(r);
            }
            return out;
        }
    }

    TextCommands::TextCommands(TextBuffer& buffer, SelectionSet& selections, EditContext context)
        : m_buffer(buffer), m_sels(selections), m_ctx(std::move(context)), m_defaultColumns(m_ctx.tabSize)
    {
    }

    void TextCommands::SetContext(EditContext context)
    {
        m_ctx = std::move(context);
        m_defaultColumns = GraphemeColumnModel(m_ctx.tabSize);
    }

    std::uint32_t GraphemeColumnModel::ColumnOf(const Rope& text, ByteOffset offset) const
    {
        const Point p = text.OffsetToPoint(offset);
        return ColumnInLine(text.Substr({ offset - p.col, offset }), m_tab);
    }

    ByteOffset GraphemeColumnModel::OffsetAtColumn(const Rope& text, std::uint32_t row, std::uint32_t column) const
    {
        const ByteOffset start = text.LineStart(row);
        const std::string line = text.Substr({ start, text.LineEnd(row) });
        std::size_t end = 0;
        LeadingColumns(line, m_tab, end, column);
        return start + end;
    }

    WordChars::WordChars() : WordChars(FromSpec("A-Za-z0-9_")) {}

    WordChars WordChars::FromSpec(std::string_view spec)
    {
        WordChars w{ std::bitset<128>{} };
        for (std::size_t i = 0; i < spec.size(); ++i)
        {
            const auto a = static_cast<unsigned char>(spec[i]);
            if (i + 2 < spec.size() && spec[i + 1] == '-')
            {
                const auto b = static_cast<unsigned char>(spec[i + 2]);
                for (unsigned c = a; c <= b && c < 128; ++c) w.ascii.set(c);
                i += 2;
            }
            else if (a < 128)
            {
                w.ascii.set(a);
            }
        }
        return w;
    }

    bool WordChars::IsWord(char32_t cp) const noexcept
    {
        if (cp < 128) return ascii.test(static_cast<std::size_t>(cp));
        return !InRanges(kNonWord, cp) && !InRanges(kUnicodeSpace, cp);
    }

    CharClass ClassifyChar(char32_t cp, bool valid, const WordChars& words) noexcept
    {
        if (!valid) return CharClass::Punctuation;
        if (cp == U'\n') return CharClass::Newline;
        if (cp == U' ' || cp == U'\t' || cp == U'\r' || cp == 0x0B || cp == 0x0C || InRanges(kUnicodeSpace, cp))
            return CharClass::Whitespace;
        return words.IsWord(cp) ? CharClass::Word : CharClass::Punctuation;
    }

    std::string TextCommands::NormalizeNewlines(std::string_view text)
    {
        std::string out;
        out.reserve(text.size());
        for (std::size_t i = 0; i < text.size(); ++i)
        {
            if (text[i] == '\r')
            {
                out.push_back('\n');
                if (i + 1 < text.size() && text[i + 1] == '\n') ++i;
            }
            else
            {
                out.push_back(text[i]);
            }
        }
        return out;
    }

    bool TextCommands::EditEach(TransactionKind kind, const PerSelectionEdit& f)
    {
        const std::vector<Selection> sels(m_sels.All().begin(), m_sels.All().end());
        std::vector<std::optional<SelectionEdit>> edits;
        edits.reserve(sels.size());
        std::vector<EditOp> ops;
        for (const Selection& s : sels)   // every f runs before the buffer changes
        {
            std::optional<SelectionEdit> e = f(s);
            if (e && !ops.empty() && (e->op.range.begin < ops.back().range.end || e->op.range.begin <= ops.back().range.begin))
                e.reset();   // would overlap or tie with the previous op: this selection keeps its place
            if (e) ops.push_back(e->op);
            edits.push_back(std::move(e));
        }
        if (ops.empty()) return false;
        const std::vector<EditShift> shifts = ShiftsOf(ops);
        m_buffer.BeginTransaction(m_sels, kind);
        if (!m_buffer.Edit(ops))   // refused: nothing changed, keep the old selections
        {
            m_buffer.EndTransaction(m_sels);
            return false;
        }
        const EditShiftMap map(shifts);
        std::vector<Selection> out;
        out.reserve(sels.size());
        for (std::size_t i = 0; i < sels.size(); ++i)
        {
            if (!edits[i])
            {
                out.push_back(MapSelection(map, sels[i], Bias::Right, Bias::Right, Bias::Left));
                continue;
            }
            Selection s = sels[i];
            const ByteOffset base = map.Map(edits[i]->op.range.begin, Bias::Left);   // the op's start after the batch
            s.anchor = base + edits[i]->anchor;
            s.head = base + edits[i]->head;
            s.goalColumn.reset();
            out.push_back(s);
        }
        m_sels.Replace(std::move(out));
        m_buffer.EndTransaction(m_sels);
        return true;
    }

    bool TextCommands::EditAndMap(TransactionKind kind, std::vector<EditOp> ops, Bias cursorBias, Bias startBias, Bias endBias)
    {
        if (ops.empty()) return false;
        const std::vector<Selection> sels(m_sels.All().begin(), m_sels.All().end());
        const std::vector<EditShift> shifts = ShiftsOf(ops);
        m_buffer.BeginTransaction(m_sels, kind);
        if (!m_buffer.Edit(ops))   // refused: nothing changed, keep the old selections
        {
            m_buffer.EndTransaction(m_sels);
            return false;
        }
        const EditShiftMap map(shifts);
        std::vector<Selection> out;
        out.reserve(sels.size());
        for (const Selection& s : sels) out.push_back(MapSelection(map, s, cursorBias, startBias, endBias));
        m_sels.Replace(std::move(out));
        m_buffer.EndTransaction(m_sels);
        return true;
    }

    void TextCommands::SetSelections(std::vector<Selection> next, std::size_t primaryIndex)
    {
        if (next.empty()) return;
        primaryIndex = std::min(primaryIndex, next.size() - 1);
        // A fresh id is above every id the set has issued AND every id the caller
        // passed, so it never collides and is always the newest so far.
        std::uint32_t top = 0;
        for (const Selection& s : next) top = std::max(top, s.id);
        const auto fresh = [&] {
            top = std::max(m_sels.AllocateId(), top + 1);
            return top;
        };
        for (std::size_t i = 0; i < next.size(); ++i)
            if (i != primaryIndex && next[i].id == 0) next[i].id = fresh();
        // The primary is the newest id (SelectionSet::Primary). Keep a caller's
        // id when it already is; otherwise hand out a fresh one.
        Selection& primary = next[primaryIndex];
        const bool newest = primary.id != 0 && std::all_of(next.begin(), next.end(), [&](const Selection& s) {
            return &s == &primary || s.id < primary.id;
        });
        if (!newest) primary.id = fresh();
        m_sels.Replace(std::move(next));
        m_sels.ClampTo(m_buffer.Text().Size());
    }

    void TextCommands::SetSelections(std::vector<Selection> next)
    {
        const std::size_t last = next.empty() ? 0 : next.size() - 1;
        SetSelections(std::move(next), last);
    }

    void TextCommands::ApplyEdits(TransactionKind kind, std::vector<EditOp> ops, std::vector<Selection> after, std::size_t primaryIndex)
    {
        if (ops.empty())
        {
            SetSelections(std::move(after), primaryIndex);   // nothing to record
            return;
        }
        if (after.empty())
        {
            EditAndMap(kind, std::move(ops), Bias::Left, Bias::Left, Bias::Right);
            return;
        }
        m_buffer.BeginTransaction(m_sels, kind);
        if (!m_buffer.Edit(ops))   // refused: keep the old selections
        {
            m_buffer.EndTransaction(m_sels);
            return;
        }
        SetSelections(std::move(after), primaryIndex);
        m_buffer.EndTransaction(m_sels);
    }

    void TextCommands::InsertText(std::string_view raw)
    {
        const std::string text = NormalizeNewlines(raw);
        if (text.empty()) return;
        EditEach(TransactionKind::Typing, [&](const Selection& s) -> std::optional<SelectionEdit> {
            return SelectionEdit{ { s.Range(), text }, text.size(), text.size() };
        });
    }

    void TextCommands::Paste(std::string_view raw)
    {
        const std::string text = NormalizeNewlines(raw);
        EditEach(TransactionKind::Other, [&](const Selection& s) -> std::optional<SelectionEdit> {
            if (s.Empty() && text.empty()) return std::nullopt;
            return SelectionEdit{ { s.Range(), text }, text.size(), text.size() };
        });
    }

    void TextCommands::InsertPerSelection(std::span<const std::string> texts)
    {
        if (texts.size() != m_sels.Size())
        {
            std::string joined;
            for (std::size_t i = 0; i < texts.size(); ++i)
            {
                if (i > 0) joined += '\n';
                joined += texts[i];
            }
            Paste(joined);
            return;
        }
        std::size_t next = 0;   // EditEach visits selections in order
        EditEach(TransactionKind::Other, [&](const Selection& s) -> std::optional<SelectionEdit> {
            const std::string text = NormalizeNewlines(texts[next++]);
            return SelectionEdit{ { s.Range(), text }, text.size(), text.size() };
        });
    }

    void TextCommands::DeleteSelections()
    {
        EditEach(TransactionKind::Other, [](const Selection& s) -> std::optional<SelectionEdit> {
            if (s.Empty()) return std::nullopt;
            return SelectionEdit{ { s.Range(), {} }, 0, 0 };
        });
    }

    void TextCommands::Backspace()
    {
        const Rope& t = m_buffer.Text();
        EditEach(TransactionKind::Deleting, [&](const Selection& s) -> std::optional<SelectionEdit> {
            if (!s.Empty()) return SelectionEdit{ { s.Range(), {} }, 0, 0 };
            if (s.head == 0) return std::nullopt;
            ByteOffset from = PrevGraphemeBoundary(t, s.head);
            if (m_ctx.insertSpaces && m_ctx.tabSize > 1)
            {
                const Point p = t.OffsetToPoint(s.head);
                if (p.col > 0 && t.Substr({ s.head - p.col, s.head }).find_first_not_of(' ') == std::string::npos)
                {
                    const std::uint32_t target = ((p.col - 1) / m_ctx.tabSize) * m_ctx.tabSize;   // the previous tab stop
                    from = s.head - (p.col - target);
                }
            }
            return SelectionEdit{ { { from, s.head }, {} }, 0, 0 };
        });
    }

    void TextCommands::Newline()
    {
        const Rope& t = m_buffer.Text();
        EditEach(TransactionKind::Typing, [&](const Selection& s) -> std::optional<SelectionEdit> {
            std::string text = "\n";
            if (m_ctx.autoIndent)
            {
                const Point p = t.OffsetToPoint(s.Start());
                const std::string line = LineText(t, p.row);
                text += line.substr(0, std::min<std::size_t>(LeadingWhitespace(line), p.col));
            }
            return SelectionEdit{ { s.Range(), text }, text.size(), text.size() };
        });
    }

    void TextCommands::Tab()
    {
        const Rope& t = m_buffer.Text();
        const auto all = m_sels.All();
        const bool multiRow = std::any_of(all.begin(), all.end(), [&](const Selection& s) {
            return t.OffsetToPoint(s.Start()).row != t.OffsetToPoint(s.End()).row;
        });
        if (multiRow)
        {
            Indent();
            return;
        }
        EditEach(TransactionKind::Typing, [&](const Selection& s) -> std::optional<SelectionEdit> {
            std::string text = "\t";
            if (m_ctx.insertSpaces)
            {
                const Point p = t.OffsetToPoint(s.Start());
                const std::uint32_t tab = std::max(m_ctx.tabSize, 1u);
                const std::uint32_t col = ColumnInLine(t.Substr({ s.Start() - p.col, s.Start() }), tab);
                text.assign(tab - col % tab, ' ');
            }
            return SelectionEdit{ { s.Range(), text }, text.size(), text.size() };
        });
    }

    void TextCommands::Indent()
    {
        const Rope& t = m_buffer.Text();
        const std::string unit = IndentUnit(m_ctx);
        std::vector<EditOp> ops;
        for (const RowSpan& block : MergedRows(t, m_sels.All(), false))
            for (std::uint32_t row = block.first; row <= block.last; ++row)
                if (!IsBlankLine(LineText(t, row))) ops.push_back({ { t.LineStart(row), t.LineStart(row) }, unit });
        // A selection that starts at a row start keeps the new indent inside it.
        EditAndMap(TransactionKind::Other, std::move(ops), Bias::Right, Bias::Left, Bias::Right);
    }

    void TextCommands::Outdent()
    {
        const Rope& t = m_buffer.Text();
        std::vector<EditOp> ops;
        for (const RowSpan& block : MergedRows(t, m_sels.All(), false))
            for (std::uint32_t row = block.first; row <= block.last; ++row)
            {
                const std::string line = LineText(t, row);
                std::size_t remove = 0;
                if (!line.empty() && line[0] == '\t') remove = 1;
                else
                    while (remove < line.size() && remove < m_ctx.tabSize && line[remove] == ' ') ++remove;
                if (remove > 0) ops.push_back({ { t.LineStart(row), t.LineStart(row) + remove }, {} });
            }
        EditAndMap(TransactionKind::Other, std::move(ops), Bias::Left, Bias::Left, Bias::Right);
    }

    void TextCommands::DeleteForward()
    {
        const Rope& t = m_buffer.Text();
        EditEach(TransactionKind::Deleting, [&](const Selection& s) -> std::optional<SelectionEdit> {
            if (!s.Empty()) return SelectionEdit{ { s.Range(), {} }, 0, 0 };
            if (s.head >= t.Size()) return std::nullopt;
            return SelectionEdit{ { { s.head, NextGraphemeBoundary(t, s.head) }, {} }, 0, 0 };
        });
    }

    std::vector<std::string> TextCommands::CopySelections() const
    {
        const Rope& t = m_buffer.Text();
        std::vector<std::string> out;
        out.reserve(m_sels.Size());
        for (const Selection& s : m_sels.All())
        {
            if (!s.Empty())
            {
                out.push_back(t.Substr(s.Range()));
                continue;
            }
            const std::uint32_t row = t.OffsetToPoint(s.head).row;
            out.push_back(t.Substr({ t.LineStart(row), t.LineEnd(row) }) + "\n");
        }
        return out;
    }

    bool TextCommands::Undo() { return m_buffer.Undo(m_sels); }
    bool TextCommands::Redo() { return m_buffer.Redo(m_sels); }

    bool TextCommands::TrimTrailingWhitespace()
    {
        const Rope& text = m_buffer.Text();
        std::vector<EditOp> ops;
        std::string line;
        for (std::uint32_t row = 0; row < text.LineCount(); ++row)
        {
            const ByteOffset b = text.LineStart(row);
            const ByteOffset e = text.LineEnd(row);
            text.CopyTo(ByteRange{ b, e }, line);
            std::size_t keep = line.size();
            while (keep > 0 && (line[keep - 1] == ' ' || line[keep - 1] == '\t'))
                --keep;
            if (keep < line.size())
                ops.push_back(EditOp{ ByteRange{ b + keep, e }, std::string{} });
        }
        if (ops.empty())
            return false;
        EditAndMap(TransactionKind::Other, std::move(ops), Bias::Left, Bias::Left, Bias::Right);
        return true;
    }

    bool TextCommands::EnsureFinalNewline()
    {
        const Rope& text = m_buffer.Text();
        const ByteOffset size = text.Size();
        if (size == 0)
            return false;
        std::string last;
        text.CopyTo(ByteRange{ size - 1, size }, last);
        if (last == "\n")
            return false;
        std::vector<EditOp> ops;
        ops.push_back(EditOp{ ByteRange{ size, size }, "\n" });   // the new break takes the file's dominant ending (EolMap)
        EditAndMap(TransactionKind::Other, std::move(ops), Bias::Left, Bias::Left, Bias::Right);
        return true;
    }

    ByteOffset TextCommands::WordRightFrom(ByteOffset p) const
    {
        const Rope& t = m_buffer.Text();
        const ByteOffset size = t.Size();
        const auto classAt = [&](ByteOffset at) {
            // Step by grapheme cluster, classify by its first code point (spec s5.1: clusters are never split).
            const Utf8::Unit u = UnitAt(t, at);
            return std::pair{ ClassifyChar(u.cp, u.valid, m_ctx.wordChars), NextGraphemeBoundary(t, at) };
        };
        if (p >= size) return size;
        if (const auto [c, next] = classAt(p); c == CharClass::Newline) return next;   // cross one line break
        ByteOffset q = p;
        while (q < size)
        {
            const auto [c, next] = classAt(q);
            if (c != CharClass::Whitespace) break;
            q = next;
        }
        if (q >= size) return size;
        const CharClass run = classAt(q).first;
        if (run == CharClass::Newline) return q;   // stop before the line break
        while (q < size)
        {
            const auto [c, next] = classAt(q);
            if (c != run) break;
            q = next;
        }
        return q;
    }

    ByteOffset TextCommands::WordLeftFrom(ByteOffset p) const
    {
        const Rope& t = m_buffer.Text();
        const auto classBefore = [&](ByteOffset at) {
            const ByteOffset start = PrevGraphemeBoundary(t, at);
            const Utf8::Unit u = UnitAt(t, start);
            return std::pair{ ClassifyChar(u.cp, u.valid, m_ctx.wordChars), start };
        };
        if (p == 0) return 0;
        if (const auto [c, start] = classBefore(p); c == CharClass::Newline) return start;
        ByteOffset q = p;
        while (q > 0)
        {
            const auto [c, start] = classBefore(q);
            if (c != CharClass::Whitespace) break;
            q = start;
        }
        if (q == 0) return 0;
        const CharClass run = classBefore(q).first;
        if (run == CharClass::Newline) return q;
        while (q > 0)
        {
            const auto [c, start] = classBefore(q);
            if (c != run) break;
            q = start;
        }
        return q;
    }

    std::pair<ByteOffset, std::uint32_t> TextCommands::VerticalTarget(ByteOffset head, std::int64_t rows,
                                                                      std::optional<std::uint32_t> goal, bool clampToRows) const
    {
        const Rope& t = m_buffer.Text();
        const ColumnModel& cm = Columns();
        const std::uint32_t col = goal ? *goal : cm.ColumnOf(t, head);
        const std::uint32_t row = t.OffsetToPoint(head).row;
        const DisplayMap* dm = m_ctx.display;
        const std::int64_t last = static_cast<std::int64_t>(dm ? dm->DisplayRowCount() : t.LineCount()) - 1;
        const std::int64_t from = dm ? dm->BufferRowToDisplay(row) : row;
        std::int64_t to = from + rows;
        if (to < 0)
        {
            if (!clampToRows) return { 0, col };
            to = 0;
        }
        if (to > last)
        {
            if (!clampToRows) return { t.Size(), col };
            to = last;
        }
        const std::uint32_t lastRow = t.LineCount() - 1;   // a lagging DisplayMap must never yield a row past the end
        const auto target = std::min(static_cast<std::uint32_t>(dm ? dm->DisplayRowToBuffer(static_cast<std::uint32_t>(to)) : to), lastRow);
        return { cm.OffsetAtColumn(t, target, col), col };
    }

    void TextCommands::MoveLeft(bool extend)
    {
        const Rope& t = m_buffer.Text();
        Move(extend, [&](const Selection& s) {
            const ByteOffset to = (!extend && !s.Empty()) ? s.Start() : PrevGraphemeBoundary(t, s.head);
            return std::pair{ to, std::optional<std::uint32_t>{} };
        });
    }

    void TextCommands::MoveRight(bool extend)
    {
        const Rope& t = m_buffer.Text();
        Move(extend, [&](const Selection& s) {
            const ByteOffset to = (!extend && !s.Empty()) ? s.End() : NextGraphemeBoundary(t, s.head);
            return std::pair{ to, std::optional<std::uint32_t>{} };
        });
    }

    void TextCommands::MoveWordLeft(bool extend)
    {
        Move(extend, [&](const Selection& s) { return std::pair{ WordLeftFrom(s.head), std::optional<std::uint32_t>{} }; });
    }

    void TextCommands::MoveWordRight(bool extend)
    {
        Move(extend, [&](const Selection& s) { return std::pair{ WordRightFrom(s.head), std::optional<std::uint32_t>{} }; });
    }

    void TextCommands::MoveUp(bool extend)
    {
        Move(extend, [&](const Selection& s) {
            const auto [to, col] = VerticalTarget(s.head, -1, s.goalColumn, false);
            return std::pair{ to, std::optional<std::uint32_t>(col) };
        });
    }

    void TextCommands::MoveDown(bool extend)
    {
        Move(extend, [&](const Selection& s) {
            const auto [to, col] = VerticalTarget(s.head, 1, s.goalColumn, false);
            return std::pair{ to, std::optional<std::uint32_t>(col) };
        });
    }

    void TextCommands::MovePageUp(std::uint32_t rows, bool extend)
    {
        Move(extend, [&](const Selection& s) {
            const auto [to, col] = VerticalTarget(s.head, -static_cast<std::int64_t>(rows), s.goalColumn, true);
            return std::pair{ to, std::optional<std::uint32_t>(col) };
        });
    }

    void TextCommands::MovePageDown(std::uint32_t rows, bool extend)
    {
        Move(extend, [&](const Selection& s) {
            const auto [to, col] = VerticalTarget(s.head, static_cast<std::int64_t>(rows), s.goalColumn, true);
            return std::pair{ to, std::optional<std::uint32_t>(col) };
        });
    }

    void TextCommands::MoveLineStart(bool extend)
    {
        const Rope& t = m_buffer.Text();
        Move(extend, [&](const Selection& s) {
            const std::uint32_t row = t.OffsetToPoint(s.head).row;
            const ByteOffset start = t.LineStart(row);
            const ByteOffset firstNonBlank = start + LeadingWhitespace(LineText(t, row));
            return std::pair{ s.head == firstNonBlank ? start : firstNonBlank, std::optional<std::uint32_t>{} };
        });
    }

    void TextCommands::MoveLineEnd(bool extend)
    {
        const Rope& t = m_buffer.Text();
        Move(extend, [&](const Selection& s) {
            return std::pair{ t.LineEnd(t.OffsetToPoint(s.head).row), std::optional<std::uint32_t>{} };
        });
    }

    void TextCommands::MoveDocumentStart(bool extend)
    {
        Move(extend, [](const Selection&) { return std::pair{ ByteOffset(0), std::optional<std::uint32_t>{} }; });
    }

    void TextCommands::MoveDocumentEnd(bool extend)
    {
        const ByteOffset end = m_buffer.Text().Size();
        Move(extend, [end](const Selection&) { return std::pair{ end, std::optional<std::uint32_t>{} }; });
    }

    void TextCommands::SelectAll()
    {
        m_buffer.BreakUndoGroup();
        m_sels.SetSingle(0, m_buffer.Text().Size());
    }

    void TextCommands::DeleteWordBack()
    {
        EditEach(TransactionKind::Deleting, [&](const Selection& s) -> std::optional<SelectionEdit> {
            if (!s.Empty()) return SelectionEdit{ { s.Range(), {} }, 0, 0 };
            const ByteOffset from = WordLeftFrom(s.head);
            if (from == s.head) return std::nullopt;
            return SelectionEdit{ { { from, s.head }, {} }, 0, 0 };
        });
    }

    void TextCommands::DeleteWordForward()
    {
        EditEach(TransactionKind::Deleting, [&](const Selection& s) -> std::optional<SelectionEdit> {
            if (!s.Empty()) return SelectionEdit{ { s.Range(), {} }, 0, 0 };
            const ByteOffset to = WordRightFrom(s.head);
            if (to == s.head) return std::nullopt;
            return SelectionEdit{ { { s.head, to }, {} }, 0, 0 };
        });
    }

    bool TextCommands::ConfirmCursorCount(std::size_t requested) const
    {
        if (requested <= m_ctx.maxCursors) return true;
        return m_ctx.confirmCursors ? m_ctx.confirmCursors(requested) : false;
    }

    std::optional<ByteOffset> TextCommands::FindForward(const Rope& text, std::string_view needle, ByteOffset from)
    {
        if (needle.empty() || from >= text.Size()) return std::nullopt;
        std::string window;   // the searched tail plus the next chunk, so a match can straddle chunks
        ByteOffset windowStart = from;
        std::optional<ByteOffset> found;
        text.ForEachChunkWhile({ from, text.Size() }, [&](std::string_view chunk) {
            window.append(chunk);
            const std::size_t at = window.find(needle);
            if (at != std::string::npos)
            {
                found = windowStart + at;
                return false;
            }
            const std::size_t keepFrom = window.size() + 1 >= needle.size() ? window.size() + 1 - needle.size() : 0;
            window.erase(0, keepFrom);
            windowStart += keepFrom;
            return true;
        });
        return found;
    }

    std::vector<ByteOffset> TextCommands::FindAll(const Rope& text, std::string_view needle)
    {
        std::vector<ByteOffset> hits;
        if (needle.empty()) return hits;
        std::string window;
        ByteOffset windowStart = 0;
        std::size_t searchFrom = 0;   // matches never overlap
        text.ForEachChunk({ 0, text.Size() }, [&](std::string_view chunk) {
            window.append(chunk);
            for (std::size_t at; (at = window.find(needle, searchFrom)) != std::string::npos;)
            {
                hits.push_back(windowStart + at);
                searchFrom = at + needle.size();
            }
            // Positions before max(searchFrom, the last needle-1 bytes) can never start a match now.
            const std::size_t tailStart = window.size() + 1 >= needle.size() ? window.size() + 1 - needle.size() : 0;
            const std::size_t cut = std::max(searchFrom, tailStart);
            window.erase(0, cut);
            windowStart += cut;
            searchFrom = 0;
        });
        return hits;
    }

    std::optional<ByteRange> TextCommands::WordRangeAt(ByteOffset offset) const
    {
        const Rope& t = m_buffer.Text();
        // Step by grapheme cluster, classify by its first code point (as the word motions do, spec s5.1).
        const auto wordAt = [&](ByteOffset at) {
            const Utf8::Unit u = UnitAt(t, at);
            return std::pair{ ClassifyChar(u.cp, u.valid, m_ctx.wordChars) == CharClass::Word, NextGraphemeBoundary(t, at) };
        };
        const auto wordBefore = [&](ByteOffset at) {
            const ByteOffset start = PrevGraphemeBoundary(t, at);
            const Utf8::Unit u = UnitAt(t, start);
            return std::pair{ ClassifyChar(u.cp, u.valid, m_ctx.wordChars) == CharClass::Word, start };
        };
        const bool here = offset < t.Size() && wordAt(offset).first;
        const bool before = offset > 0 && wordBefore(offset).first;
        if (!here && !before) return std::nullopt;
        ByteOffset begin = offset, end = offset;
        while (begin > 0)
        {
            const auto [w, start] = wordBefore(begin);
            if (!w) break;
            begin = start;
        }
        while (end < t.Size())
        {
            const auto [w, next] = wordAt(end);
            if (!w) break;
            end = next;
        }
        return ByteRange{ begin, end };
    }

    bool TextCommands::IsGraphemeBoundary(ByteOffset at) const
    {
        const Rope& t = m_buffer.Text();
        return at == 0 || at >= t.Size() || NextGraphemeBoundary(t, PrevGraphemeBoundary(t, at)) == at;
    }

    bool TextCommands::IsWholeWord(ByteRange r) const
    {
        const Rope& t = m_buffer.Text();
        const auto wordAt = [&](ByteOffset at) {
            const Utf8::Unit u = UnitAt(t, at);
            return ClassifyChar(u.cp, u.valid, m_ctx.wordChars) == CharClass::Word;
        };
        if (r.begin > 0 && wordAt(PrevGraphemeBoundary(t, r.begin))) return false;
        return r.end >= t.Size() || !wordAt(r.end);
    }

    bool TextCommands::MatchAccepted(ByteRange r, bool wholeWord) const
    {
        return IsGraphemeBoundary(r.begin) && IsGraphemeBoundary(r.end) && (!wholeWord || IsWholeWord(r));
    }

    // Word mode (Sublime): the needle came from an empty cursor expanded to its word, so every later
    // match must be word-bounded. It lasts while the selection set is exactly what AddNextMatch left
    // behind (same needle, same ids and ranges); any other selection change drops it implicitly.
    bool TextCommands::WordModeActive(const std::string& needle) const
    {
        if (!m_wordMode || m_wordMode->needle != needle) return false;
        const auto all = m_sels.All();
        if (all.size() != m_wordMode->sels.size()) return false;
        for (std::size_t i = 0; i < all.size(); ++i)
        {
            const Selection& a = all[i];
            const Selection& b = m_wordMode->sels[i];
            if (a.id != b.id || a.anchor != b.anchor || a.head != b.head) return false;
        }
        return true;
    }

    void TextCommands::RememberWordMode(const std::string& needle)
    {
        const auto all = m_sels.All();
        m_wordMode = WordMode{ needle, std::vector<Selection>(all.begin(), all.end()) };
    }

    bool TextCommands::AddNextMatch()
    {
        const Rope& t = m_buffer.Text();
        m_buffer.BreakUndoGroup();
        const Selection primary = m_sels.Primary();
        if (primary.Empty())
        {
            bool any = false;   // first press: every cursor selects its word (Sublime)
            m_sels.MoveWith([&](Selection& s) {
                if (!s.Empty()) return;
                if (const std::optional<ByteRange> w = WordRangeAt(s.head))
                {
                    s.anchor = w->begin;
                    s.head = w->end;
                    s.goalColumn.reset();
                    any = true;
                }
            });
            m_wordMode.reset();
            if (any)
            {
                const Selection p = m_sels.Primary();
                if (!p.Empty()) RememberWordMode(t.Substr(p.Range()));
            }
            return any;
        }
        const std::string needle = t.Substr(primary.Range());
        const bool wholeWord = WordModeActive(needle);
        const auto overlapsSelection = [&](ByteRange r) {
            const auto all = m_sels.All();
            return std::any_of(all.begin(), all.end(), [&](const Selection& s) { return s.Start() < r.end && r.begin < s.End(); });
        };
        const auto tryFrom = [&](ByteOffset from, ByteOffset limit) -> std::optional<ByteRange> {
            for (std::optional<ByteOffset> hit = FindForward(t, needle, from); hit && *hit < limit; hit = FindForward(t, needle, *hit + 1))
            {
                const ByteRange r{ *hit, *hit + needle.size() };
                if (MatchAccepted(r, wholeWord) && !overlapsSelection(r)) return r;
            }
            return std::nullopt;
        };
        std::optional<ByteRange> next = tryFrom(primary.End(), t.Size() + 1);
        if (!next) next = tryFrom(0, primary.Start());   // wrap
        if (!next || !ConfirmCursorCount(m_sels.Size() + 1)) return false;
        m_sels.Add(next->begin, next->end);
        if (wholeWord) RememberWordMode(needle);
        return true;
    }

    bool TextCommands::SelectAllMatches()
    {
        const Rope& t = m_buffer.Text();
        const Selection primary = m_sels.Primary();
        ByteRange range = primary.Range();
        bool wholeWord = false;
        if (primary.Empty())
        {
            const std::optional<ByteRange> w = WordRangeAt(primary.head);
            if (!w) return false;
            range = *w;
            wholeWord = true;   // expanded from an empty cursor: word-bounded matches only
        }
        const std::string needle = t.Substr(range);
        if (!primary.Empty()) wholeWord = WordModeActive(needle);   // continues an AddNextMatch run that began on an empty cursor
        // Left to right, non-overlapping; a hit overlapping the primary's own range is dropped so the
        // primary keeps exactly the range it had.
        std::vector<ByteRange> hits;
        ByteOffset from = 0;
        for (std::optional<ByteOffset> hit = FindForward(t, needle, from); hit; hit = FindForward(t, needle, from))
        {
            const ByteRange r{ *hit, *hit + needle.size() };
            const bool overlapsPrimary = r.begin < range.end && range.begin < r.end;
            if ((r == range || !overlapsPrimary) && MatchAccepted(r, wholeWord))
            {
                hits.push_back(r);
                from = r.end;
            }
            else
            {
                from = *hit + 1;
            }
        }
        if (std::none_of(hits.begin(), hits.end(), [&](ByteRange r) { return r == range; }))
        {
            hits.push_back(range);   // the primary's range always survives
            std::sort(hits.begin(), hits.end(), [](ByteRange x, ByteRange y) { return x.begin < y.begin; });
        }
        if (!ConfirmCursorCount(hits.size())) return false;
        m_buffer.BreakUndoGroup();
        std::vector<Selection> sels;
        sels.reserve(hits.size());
        for (const ByteRange r : hits)
            if (!(r == range)) sels.push_back({ m_sels.AllocateId(), r.begin, r.end, std::nullopt });
        sels.push_back({ m_sels.AllocateId(), range.begin, range.end, std::nullopt });   // allocated last: the primary
        m_sels.Replace(std::move(sels));
        m_wordMode.reset();
        return true;
    }

    bool TextCommands::SplitSelectionIntoLines()
    {
        const Rope& t = m_buffer.Text();
        std::vector<Selection> out;
        bool split = false;
        for (const Selection& s : m_sels.All())
        {
            const Point a = t.OffsetToPoint(s.Start());
            const Point b = t.OffsetToPoint(s.End());
            if (s.Empty() || a.row == b.row)
            {
                out.push_back(s);
                continue;
            }
            split = true;
            for (std::uint32_t row = a.row; row <= b.row; ++row)
            {
                const ByteOffset begin = row == a.row ? s.Start() : t.LineStart(row);
                const ByteOffset end = row == b.row ? s.End() : t.LineEnd(row);
                if (row == b.row && b.col == 0) break;   // a selection ending at a row start does not take that row
                out.push_back({ m_sels.AllocateId(), begin, end, std::nullopt });
            }
        }
        if (!split || !ConfirmCursorCount(out.size())) return false;
        m_buffer.BreakUndoGroup();
        m_sels.Replace(std::move(out));
        return true;
    }

    bool TextCommands::AddCursorAbove() { return AddCursorVertical(-1); }
    bool TextCommands::AddCursorBelow() { return AddCursorVertical(1); }

    bool TextCommands::AddCursorVertical(int direction)
    {
        const Rope& t = m_buffer.Text();
        const auto all = m_sels.All();
        const Selection edge = direction > 0 ? all.back() : all.front();
        const std::uint32_t headRow = t.OffsetToPoint(edge.head).row;
        const std::uint32_t anchorRow = t.OffsetToPoint(edge.anchor).row;
        const std::uint32_t edgeRow = direction > 0 ? std::max(headRow, anchorRow) : std::min(headRow, anchorRow);
        const DisplayMap* dm = m_ctx.display;
        const std::int64_t from = dm ? dm->BufferRowToDisplay(edgeRow) : edgeRow;
        const std::int64_t last = static_cast<std::int64_t>(dm ? dm->DisplayRowCount() : t.LineCount()) - 1;
        const std::int64_t to = from + direction;
        if (to < 0 || to > last) return false;
        if (!ConfirmCursorCount(m_sels.Size() + 1)) return false;
        const auto row = static_cast<std::uint32_t>(dm ? dm->DisplayRowToBuffer(static_cast<std::uint32_t>(to)) : to);
        const ColumnModel& cm = Columns();
        const std::uint32_t headCol = edge.goalColumn.value_or(cm.ColumnOf(t, edge.head));
        const ByteOffset head = cm.OffsetAtColumn(t, row, headCol);
        const ByteOffset anchor = edge.Empty() ? head : cm.OffsetAtColumn(t, row, cm.ColumnOf(t, edge.anchor));
        m_buffer.BreakUndoGroup();
        m_sels.Add(anchor, head, headCol);
        return true;
    }

    void TextCommands::SingleSelection()
    {
        m_buffer.BreakUndoGroup();
        const Selection primary = m_sels.Primary();
        m_sels.Replace({ primary });
    }

    void TextCommands::SelectLine()
    {
        const Rope& t = m_buffer.Text();
        const auto endOf = [&](std::uint32_t row) { return row + 1 < t.LineCount() ? t.LineStart(row + 1) : t.Size(); };
        m_buffer.BreakUndoGroup();
        m_sels.MoveWith([&](Selection& s) {
            const RowSpan r = RowsOf(t, s);
            const ByteOffset begin = t.LineStart(r.first);
            ByteOffset end = endOf(r.last);
            if (!s.Empty() && s.Start() == begin && s.End() == end) end = endOf(r.last + 1);   // already whole rows: one more
            s.anchor = begin;
            s.head = end;
            s.goalColumn.reset();
        });
    }

    bool TextCommands::DuplicateLines()
    {
        const Rope& t = m_buffer.Text();
        // Two kinds of insertion: a cursor row's copy goes at the row START (above
        // the original row), a selection's copy right after the selection END. In
        // selection order they can come out of offset order (a selection, then a
        // cursor on the same row: "^ab|c|") and can meet at one offset (a selection
        // ending where a cursor's row starts). So sort them, and merge equal
        // offsets into one op: the selection copy first (it belongs right after
        // the selection), then the row copy (right before its row). No insertion
        // is ever dropped.
        struct Insert
        {
            ByteOffset at;
            bool rowCopy;
            std::string text;
        };
        std::vector<Insert> inserts;
        std::optional<std::uint32_t> lastRow;   // cursor rows never decrease in selection order
        for (const Selection& s : m_sels.All())
        {
            if (s.Empty())
            {
                const std::uint32_t row = t.OffsetToPoint(s.head).row;
                if (lastRow == row) continue;   // one copy per row
                lastRow = row;
                inserts.push_back({ t.LineStart(row), true, LineText(t, row) + "\n" });
            }
            else
            {
                inserts.push_back({ s.End(), false, t.Substr(s.Range()) });
            }
        }
        std::stable_sort(inserts.begin(), inserts.end(), [](const Insert& a, const Insert& b) {
            return a.at != b.at ? a.at < b.at : (!a.rowCopy && b.rowCopy);
        });
        std::vector<EditOp> ops;
        for (Insert& in : inserts)
        {
            if (!ops.empty() && ops.back().range.begin == in.at)
            {
                ops.back().text += in.text;
                continue;
            }
            ops.push_back({ { in.at, in.at }, std::move(in.text) });
        }
        // Cursors ride the original (now lower) row: Right. A selection stays on its
        // original text: its start moves past any copy inserted AT it (a row copy of
        // its own row, or the copy of a selection ending there): Right; its end stays
        // before its own copy: Left.
        return EditAndMap(TransactionKind::Other, std::move(ops), Bias::Right, Bias::Right, Bias::Left);
    }

    bool TextCommands::DeleteLines()
    {
        const Rope& t = m_buffer.Text();
        const std::uint32_t lastRow = t.LineCount() - 1;
        const auto all = m_sels.All();
        const std::vector<RowSpan> blocks = MergedRows(t, all, true);
        const ColumnModel& cm = Columns();
        std::vector<EditOp> ops;
        std::vector<std::uint32_t> columns;
        std::size_t si = 0;
        for (const RowSpan& b : blocks)
        {
            while (si + 1 < all.size() && RowsOf(t, all[si]).first < b.first) ++si;
            columns.push_back(cm.ColumnOf(t, all[si].head));
            if (b.last < lastRow) ops.push_back({ { t.LineStart(b.first), t.LineStart(b.last + 1) }, {} });
            else if (b.first > 0) ops.push_back({ { t.LineEnd(b.first - 1), t.Size() }, {} });   // the last rows take the break before them
            else ops.push_back({ { 0, t.Size() }, {} });
        }
        m_buffer.BeginTransaction(m_sels, TransactionKind::Other);
        if (!m_buffer.Edit(ops))   // refused: keep the old selections
        {
            m_buffer.EndTransaction(m_sels);
            return false;
        }
        const Rope& after = m_buffer.Text();
        std::vector<Selection> out;
        std::uint32_t removed = 0;
        for (std::size_t k = 0; k < blocks.size(); ++k)
        {
            const RowSpan& b = blocks[k];
            const bool tail = b.last >= lastRow;
            const std::uint32_t row = (tail && b.first > 0 ? b.first - 1 : b.first) - removed;
            removed += b.last - b.first + 1;
            const ByteOffset at = cm.OffsetAtColumn(after, std::min(row, after.LineCount() - 1), columns[k]);
            out.push_back({ m_sels.AllocateId(), at, at, std::nullopt });
        }
        m_sels.Replace(std::move(out));
        m_buffer.EndTransaction(m_sels);
        return true;
    }

    bool TextCommands::MoveLinesUp() { return MoveLines(-1); }
    bool TextCommands::MoveLinesDown() { return MoveLines(1); }

    bool TextCommands::MoveLines(int direction)
    {
        const Rope& t = m_buffer.Text();
        const std::uint32_t lastRow = t.LineCount() - 1;
        const auto all = m_sels.All();
        const std::vector<RowSpan> blocks = MergedRows(t, all, true);
        if (direction < 0 ? blocks.front().first == 0 : blocks.back().last == lastRow) return false;   // Sublime: nothing moves
        std::vector<EditOp> ops;
        std::vector<std::int64_t> deltas;   // each op keeps its length, so only its own selections move
        for (const RowSpan& b : blocks)
        {
            const std::string block = t.Substr({ t.LineStart(b.first), t.LineEnd(b.last) });
            if (direction < 0)
            {
                const std::string prev = LineText(t, b.first - 1);
                ops.push_back({ { t.LineStart(b.first - 1), t.LineEnd(b.last) }, block + "\n" + prev });
                deltas.push_back(-static_cast<std::int64_t>(prev.size() + 1));
            }
            else
            {
                const std::string next = LineText(t, b.last + 1);
                ops.push_back({ { t.LineStart(b.first), t.LineEnd(b.last + 1) }, next + "\n" + block });
                deltas.push_back(static_cast<std::int64_t>(next.size() + 1));
            }
        }
        const ByteOffset size = t.Size();
        std::vector<Selection> out;
        std::size_t k = 0;
        for (Selection s : all)
        {
            while (k + 1 < blocks.size() && RowsOf(t, s).first > blocks[k].last) ++k;
            const auto shift = [&](ByteOffset o) {
                return std::min<ByteOffset>(static_cast<ByteOffset>(std::max<std::int64_t>(0, static_cast<std::int64_t>(o) + deltas[k])), size);
            };
            s.anchor = shift(s.anchor);
            s.head = shift(s.head);
            out.push_back(s);
        }
        m_buffer.BreakUndoGroup();
        m_buffer.BeginTransaction(m_sels, TransactionKind::Other);
        if (!m_buffer.Edit(ops))   // refused: keep the old selections
        {
            m_buffer.EndTransaction(m_sels);
            return false;
        }
        m_sels.Replace(std::move(out));
        m_buffer.EndTransaction(m_sels);
        return true;
    }

    bool TextCommands::JoinLines()
    {
        const Rope& t = m_buffer.Text();
        const std::uint32_t lastRow = t.LineCount() - 1;
        std::vector<EditOp> ops;
        for (RowSpan b : MergedRows(t, m_sels.All(), false))
        {
            if (b.first == b.last) b.last = std::min(b.first + 1, lastRow);   // a single row joins the next
            for (std::uint32_t r = b.first; r < b.last; ++r)
            {
                const std::string next = LineText(t, r + 1);
                const std::size_t indent = LeadingWhitespace(next);
                const ByteOffset begin = t.LineEnd(r);
                if (!ops.empty() && begin <= ops.back().range.begin) continue;
                // Neovim J (nojoinspaces): the next indentation goes; one space is added unless the
                // row already ends in a space or tab, or the next row is empty.
                const std::string cur = LineText(t, r);
                const bool endsInBlank = !cur.empty() && (cur.back() == ' ' || cur.back() == '\t');
                const bool addSpace = indent != next.size() && !endsInBlank;
                ops.push_back({ { begin, t.LineStart(r + 1) + indent }, addSpace ? std::string(" ") : std::string() });
            }
        }
        // A cursor at the join stays before the space; a selection grows over the joined rows.
        return EditAndMap(TransactionKind::Other, std::move(ops), Bias::Left, Bias::Left, Bias::Right);
    }

    bool TextCommands::ToggleLineComment()
    {
        const std::string& token = m_ctx.comment.line;
        if (token.empty())
            return !m_ctx.comment.blockBegin.empty() && !m_ctx.comment.blockEnd.empty() && ToggleBlockComment();
        const Rope& t = m_buffer.Text();
        std::vector<std::uint32_t> rows;
        for (const RowSpan& b : MergedRows(t, m_sels.All(), false))
            for (std::uint32_t r = b.first; r <= b.last; ++r) rows.push_back(r);

        std::size_t minIndent = std::string::npos;
        bool allCommented = true;
        bool any = false;
        for (const std::uint32_t r : rows)
        {
            const std::string line = LineText(t, r);
            const std::size_t ws = LeadingWhitespace(line);
            if (ws == line.size()) continue;   // blank rows neither decide nor change
            any = true;
            minIndent = std::min(minIndent, ws);
            if (line.compare(ws, token.size(), token) != 0) allCommented = false;
        }
        if (!any) return false;

        std::vector<EditOp> ops;
        for (const std::uint32_t r : rows)
        {
            const std::string line = LineText(t, r);
            const std::size_t ws = LeadingWhitespace(line);
            if (ws == line.size()) continue;
            const ByteOffset start = t.LineStart(r);
            if (allCommented)
            {
                std::size_t end = ws + token.size();
                if (end < line.size() && line[end] == ' ') ++end;
                ops.push_back({ { start + ws, start + end }, {} });
            }
            else
            {
                ops.push_back({ { start + minIndent, start + minIndent }, token + " " });
            }
        }
        return EditAndMap(TransactionKind::Other, std::move(ops), Bias::Right, Bias::Left, Bias::Right);
    }

    bool TextCommands::ToggleBlockComment()
    {
        const std::string& open = m_ctx.comment.blockBegin;
        const std::string& close = m_ctx.comment.blockEnd;
        if (open.empty() || close.empty()) return !m_ctx.comment.line.empty() && ToggleLineComment();
        const Rope& t = m_buffer.Text();
        return EditEach(TransactionKind::Other, [&](const Selection& s) -> std::optional<SelectionEdit> {
            if (s.Empty())
            {
                return SelectionEdit{ { s.Range(), open + close }, open.size(), open.size() };
            }
            const std::string inner = t.Substr(s.Range());
            const std::size_t lead = inner.find_first_not_of(" \t\n");
            const std::size_t trail = inner.find_last_not_of(" \t\n");
            std::string text;
            if (lead != std::string::npos && trail + 1 >= lead + open.size() + close.size()
                && inner.compare(lead, open.size(), open) == 0 && inner.compare(trail + 1 - close.size(), close.size(), close) == 0)
            {
                std::size_t b = lead + open.size();
                if (b < inner.size() && inner[b] == ' ') ++b;
                std::size_t e = trail + 1 - close.size();
                if (e > b && inner[e - 1] == ' ') --e;
                text = inner.substr(0, lead) + inner.substr(b, e - b) + inner.substr(trail + 1);
            }
            else
            {
                text = open + " " + inner + " " + close;   // padded: the unwrap above is its exact inverse
            }
            const ByteOffset n = text.size();
            return SelectionEdit{ { s.Range(), text }, s.Reversed() ? n : 0, s.Reversed() ? 0 : n };
        });
    }
}
