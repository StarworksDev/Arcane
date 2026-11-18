#include <Arcane/Text/Syntax/StateTable.hpp>

#include <functional>
#include <mutex>

namespace Arcane::Text
{
    std::size_t StateTable::Hash::operator()(const std::vector<StateFrame>& s) const noexcept
    {
        std::size_t h = s.size();
        for (const StateFrame& f : s)
        {
            h ^= std::hash<const void*>{}(f.grammar) + 0x9e3779b97f4a7c15ull + (h << 6) + (h >> 2);
            h ^= std::hash<std::uint32_t>{}(f.rule) + 0x9e3779b97f4a7c15ull + (h << 6) + (h >> 2);
        }
        return h;
    }

    StateTable::StateTable()
    {
        m_stacks.emplace_back();
        m_ids.emplace(std::vector<StateFrame>{}, kRoot);
    }

    StateId StateTable::Intern(std::span<const StateFrame> frames)
    {
        if (frames.empty()) return kRoot;
        std::vector<StateFrame> key(frames.begin(), frames.end());
        {
            std::shared_lock lock(m_mutex);
            if (const auto it = m_ids.find(key); it != m_ids.end()) return it->second;
        }
        std::unique_lock lock(m_mutex);
        if (const auto it = m_ids.find(key); it != m_ids.end()) return it->second;
        const StateId id = static_cast<StateId>(m_stacks.size());
        m_stacks.push_back(key);
        m_ids.emplace(std::move(key), id);
        return id;
    }

    std::vector<StateFrame> StateTable::Frames(StateId id) const
    {
        std::shared_lock lock(m_mutex);
        return id < m_stacks.size() ? m_stacks[id] : std::vector<StateFrame>{};
    }

    std::size_t StateTable::Size() const
    {
        std::shared_lock lock(m_mutex);
        return m_stacks.size();
    }
}
