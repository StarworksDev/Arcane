#include "TextEditor/View/TextMouse.hpp"

#include <algorithm>

namespace Arcane::Editor
{
    namespace
    {
        Text::ByteOffset Lo(const Text::Selection& s) { return std::min(s.anchor, s.head); }
        Text::ByteOffset Hi(const Text::Selection& s) { return std::max(s.anchor, s.head); }
    }

    void TextMouseGesture::Press(const MouseHit& hit, int clickCount, bool ctrl, bool shift, bool alt,
                                 std::span<const Text::Selection> current, const MouseModel& model)
    {
        const int clicks = ((std::max(1, clickCount) - 1) % 3) + 1;
        m_base.clear();
        m_pending.clear();
        m_removedOnly = false;
        m_anchorRow = hit.row;
        m_anchorX = hit.x;

        if (alt)
        {
            if (ctrl) m_base.assign(current.begin(), current.end());
            m_mode = DragMode::Column;
            Drag(hit, model);
            return;
        }
        if (shift && !current.empty() && clicks == 1)
        {
            const Text::Selection primary = current.back();   // the caller passes the set with its primary last
            for (std::size_t i = 0; i + 1 < current.size(); ++i) m_base.push_back(current[i]);
            m_anchor = primary.anchor;
            m_mode = DragMode::Char;
            m_pending = { Sel(m_anchor, hit.offset) };
            return;
        }
        if (ctrl)
        {
            m_base.assign(current.begin(), current.end());
            if (clicks == 1)
            {
                // On a caret, or inside a selection: remove it (never the last one).
                const auto hitIt = std::find_if(m_base.begin(), m_base.end(), [&](const Text::Selection& s)
                {
                    return s.anchor == s.head ? s.head == hit.offset : (hit.offset >= Lo(s) && hit.offset <= Hi(s));
                });
                if (hitIt != m_base.end() && m_base.size() > 1)
                {
                    m_base.erase(hitIt);
                    m_mode = DragMode::Char;
                    m_removedOnly = true;
                    return;
                }
                if (hitIt != m_base.end())
                {
                    m_mode = DragMode::Char;
                    m_removedOnly = true;   // the only cursor: keep it as it is
                    return;
                }
            }
        }
        m_anchor = hit.offset;
        switch (clicks)
        {
        case 2:
            m_mode = DragMode::Word;
            m_origin = model.wordAt(hit.offset);
            m_pending = { Sel(m_origin.begin, m_origin.end) };
            break;
        case 3:
            m_mode = DragMode::Line;
            m_origin = model.lineWithBreak(hit.row);
            m_pending = { Sel(m_origin.begin, m_origin.end) };
            break;
        default:
            m_mode = DragMode::Char;
            m_pending = { Sel(hit.offset, hit.offset) };
            break;
        }
    }

    void TextMouseGesture::Drag(const MouseHit& hit, const MouseModel& model)
    {
        if (m_removedOnly)
            return;
        switch (m_mode)
        {
        case DragMode::None:
            return;
        case DragMode::Char:
            m_pending = { Sel(m_anchor, hit.offset) };
            return;
        case DragMode::Word:
        case DragMode::Line:
        {
            const Text::ByteRange r = m_mode == DragMode::Word ? model.wordAt(hit.offset) : model.lineWithBreak(hit.row);
            if (r.begin >= m_origin.begin)
                m_pending = { Sel(m_origin.begin, std::max(r.end, m_origin.end)) };
            else
                m_pending = { Sel(m_origin.end, r.begin) };   // dragging backwards: head before the anchor word
            return;
        }
        case DragMode::Column:
        {
            m_pending.clear();
            const std::uint32_t r0 = std::min(m_anchorRow, hit.row), r1 = std::max(m_anchorRow, hit.row);
            for (std::uint32_t row = r0; row <= r1; ++row)
                m_pending.push_back(Sel(model.offsetAtRowX(row, m_anchorX), model.offsetAtRowX(row, hit.x)));
            return;
        }
        }
    }

    std::vector<Text::Selection> TextMouseGesture::Preview() const
    {
        std::vector<Text::Selection> out = m_base;
        out.insert(out.end(), m_pending.begin(), m_pending.end());
        return out;
    }

    std::vector<Text::Selection> TextMouseGesture::Release()
    {
        std::vector<Text::Selection> out = Preview();
        m_mode = DragMode::None;
        m_base.clear();
        m_pending.clear();
        m_removedOnly = false;
        return out;
    }
}
