#pragma once

// A gap buffer of T (the highlight cache's per-row entries, spec s4.4). Every
// slot of the backing vector holds a live T; the gap's slots are kept at T{}
// so erased entries release their memory. T must be default-constructible
// and copyable (move-assignable).

#include <algorithm>
#include <cassert>
#include <cstddef>
#include <vector>

namespace Arcane::Text
{
    template <class T>
    class GapVector
    {
    public:
        [[nodiscard]] std::size_t size() const noexcept { return m_buf.size() - (m_gapEnd - m_gapBegin); }

        [[nodiscard]] T& operator[](std::size_t i) noexcept
        {
            assert(i < size());
            return m_buf[i < m_gapBegin ? i : i + (m_gapEnd - m_gapBegin)];
        }
        [[nodiscard]] const T& operator[](std::size_t i) const noexcept
        {
            assert(i < size());
            return m_buf[i < m_gapBegin ? i : i + (m_gapEnd - m_gapBegin)];
        }

        void Assign(std::size_t count)
        {
            m_buf.clear();
            m_buf.resize(count);
            m_gapBegin = m_gapEnd = count;
        }

        // Erases [at, at + eraseCount) and inserts insertCount T{} at `at`.
        void Replace(std::size_t at, std::size_t eraseCount, std::size_t insertCount)
        {
            assert(at <= size() && eraseCount <= size() - at);
            MoveGap(at);
            for (std::size_t i = 0; i < eraseCount; ++i) m_buf[m_gapEnd + i] = T{};
            m_gapEnd += eraseCount;
            if (m_gapEnd - m_gapBegin < insertCount) Grow(insertCount);
            for (std::size_t i = 0; i < insertCount; ++i) m_buf[m_gapBegin + i] = T{};
            m_gapBegin += insertCount;
        }

    private:
        void MoveGap(std::size_t at)
        {
            // An empty gap has nothing to move around: shifting the elements onto themselves
            // (move/move_backward with d_first == first) breaks the algorithms' no-overlap precondition.
            if (m_gapBegin == m_gapEnd)
            {
                m_gapBegin = m_gapEnd = at;
                return;
            }
            if (at < m_gapBegin)
            {
                const std::size_t n = m_gapBegin - at;
                std::move_backward(m_buf.begin() + static_cast<std::ptrdiff_t>(at), m_buf.begin() + static_cast<std::ptrdiff_t>(m_gapBegin),
                                   m_buf.begin() + static_cast<std::ptrdiff_t>(m_gapEnd));
                for (std::size_t i = 0; i < std::min(n, m_gapEnd - m_gapBegin); ++i) m_buf[at + i] = T{};
                m_gapBegin -= n;
                m_gapEnd -= n;
            }
            else if (at > m_gapBegin)
            {
                const std::size_t n = at - m_gapBegin;
                std::move(m_buf.begin() + static_cast<std::ptrdiff_t>(m_gapEnd), m_buf.begin() + static_cast<std::ptrdiff_t>(m_gapEnd + n),
                          m_buf.begin() + static_cast<std::ptrdiff_t>(m_gapBegin));
                for (std::size_t i = 0; i < std::min(n, m_gapEnd - m_gapBegin); ++i) m_buf[m_gapEnd + n - 1 - i] = T{};
                m_gapBegin += n;
                m_gapEnd += n;
            }
        }

        void Grow(std::size_t need)
        {
            const std::size_t gap = m_gapEnd - m_gapBegin;
            const std::size_t extra = std::max(need - gap, m_buf.size() / 2 + 64);   // geometric growth
            m_buf.insert(m_buf.begin() + static_cast<std::ptrdiff_t>(m_gapEnd), extra, T{});
            m_gapEnd += extra;
        }

        std::vector<T> m_buf;
        std::size_t m_gapBegin = 0;
        std::size_t m_gapEnd = 0;
    };
}
