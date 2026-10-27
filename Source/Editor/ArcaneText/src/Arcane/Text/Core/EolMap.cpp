#include <Arcane/Text/Core/EolMap.hpp>

#include <algorithm>

namespace Arcane::Text
{
    namespace
    {
        auto LowerBound(std::vector<EolException>& v, std::uint32_t row)
        {
            return std::lower_bound(v.begin(), v.end(), row, [](const EolException& e, std::uint32_t r) { return e.row < r; });
        }
    }

    Eol EolMap::StyleOf(std::uint32_t row) const noexcept
    {
        const auto it = std::lower_bound(m_exceptions.begin(), m_exceptions.end(), row,
                                         [](const EolException& e, std::uint32_t r) { return e.row < r; });
        return (it != m_exceptions.end() && it->row == row) ? it->eol : m_dominant;
    }

    void EolMap::SetStyle(std::uint32_t row, Eol eol)
    {
        if (!m_exceptions.empty() && m_exceptions.back().row < row)   // the decoder's append path
        {
            if (eol != m_dominant) m_exceptions.push_back({ row, eol });
            return;
        }
        const auto it = LowerBound(m_exceptions, row);
        const bool present = it != m_exceptions.end() && it->row == row;
        if (eol == m_dominant)
        {
            if (present) m_exceptions.erase(it);
            return;
        }
        if (present) it->eol = eol;
        else m_exceptions.insert(it, { row, eol });
    }

    std::vector<EolException> EolMap::ApplyEdit(std::uint32_t firstRow, std::uint32_t removed, std::uint32_t inserted)
    {
        const auto lo = LowerBound(m_exceptions, firstRow);
        const auto hi = std::lower_bound(lo, m_exceptions.end(), firstRow + removed,
                                         [](const EolException& e, std::uint32_t r) { return e.row < r; });
        std::vector<EolException> gone(lo, hi);
        const auto rest = m_exceptions.erase(lo, hi);
        const std::int64_t delta = static_cast<std::int64_t>(inserted) - static_cast<std::int64_t>(removed);
        if (delta != 0)
            for (auto it = rest; it != m_exceptions.end(); ++it) it->row = static_cast<std::uint32_t>(static_cast<std::int64_t>(it->row) + delta);
        return gone;
    }

    void EolMap::Restore(std::span<const EolException> exceptions)
    {
        for (const EolException& e : exceptions) SetStyle(e.row, e.eol);
    }

    void EolMap::AppendRows(std::uint32_t firstRow, const EolMap& tail, std::uint32_t tailBreaks)
    {
        for (std::uint32_t i = 0; i < tailBreaks; ++i) SetStyle(firstRow + i, tail.StyleOf(i));
    }

    std::string_view EolMap::Bytes(Eol eol) noexcept
    {
        switch (eol)
        {
        case Eol::CRLF: return "\r\n";
        case Eol::CR: return "\r";
        default: return "\n";
        }
    }
}
