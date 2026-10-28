#include <Arcane/Text/Core/TextCommands.hpp>

#include <Arcane/Text/Core/Graphemes.hpp>

#include <algorithm>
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
        : m_buffer(buffer), m_sels(selections), m_ctx(std::move(context))
    {
    }

    void TextCommands::SetContext(EditContext context) { m_ctx = std::move(context); }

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

    void TextCommands::EditEach(TransactionKind kind, const PerSelectionEdit& f)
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
        const std::vector<EditShift> shifts = ShiftsOf(ops);
        m_buffer.BeginTransaction(m_sels, kind);
        if (!m_buffer.Edit(ops))   // refused: nothing changed, keep the old selections
        {
            m_buffer.EndTransaction(m_sels);
            return;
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
    }

    void TextCommands::EditAndMap(TransactionKind kind, std::vector<EditOp> ops, Bias cursorBias, Bias startBias, Bias endBias)
    {
        if (ops.empty()) return;
        const std::vector<Selection> sels(m_sels.All().begin(), m_sels.All().end());
        const std::vector<EditShift> shifts = ShiftsOf(ops);
        m_buffer.BeginTransaction(m_sels, kind);
        if (!m_buffer.Edit(ops))   // refused: nothing changed, keep the old selections
        {
            m_buffer.EndTransaction(m_sels);
            return;
        }
        const EditShiftMap map(shifts);
        std::vector<Selection> out;
        out.reserve(sels.size());
        for (const Selection& s : sels) out.push_back(MapSelection(map, s, cursorBias, startBias, endBias));
        m_sels.Replace(std::move(out));
        m_buffer.EndTransaction(m_sels);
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
}
