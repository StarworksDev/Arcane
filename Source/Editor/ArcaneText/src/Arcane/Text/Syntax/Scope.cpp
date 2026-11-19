#include <Arcane/Text/Syntax/Scope.hpp>

#include <mutex>

namespace Arcane::Text
{
    std::uint8_t RunFlagsForScopeName(std::string_view name) noexcept
    {
        const std::string_view first = name.substr(0, name.find('.'));
        if (first == "string") return kRunString;
        if (first == "comment") return kRunComment;
        // An object key (JSON, YAML, TOML, INI: entity.name.key.*) is literal text, so bracket matching
        // (s4.6) skips the brackets inside it exactly as inside a string -- {"a}":1} (finding 3.11).
        // Dotted-prefix match, like ScopeMap's: "entity.name.keyword" is not under it.
        constexpr std::string_view key = "entity.name.key";
        if (name.starts_with(key) && (name.size() == key.size() || name[key.size()] == '.')) return kRunString;
        return kRunNone;
    }

    ScopeTable::ScopeTable()
    {
        m_names.emplace_back();
        m_flags.push_back(kRunNone);
        m_ids.emplace(std::string(), 0u);
    }

    ScopeId ScopeTable::Intern(std::string_view name)
    {
        {
            std::shared_lock lock(m_mutex);
            if (const auto it = m_ids.find(name); it != m_ids.end()) return it->second;
        }
        std::unique_lock lock(m_mutex);
        if (const auto it = m_ids.find(name); it != m_ids.end()) return it->second;   // raced
        const ScopeId id = static_cast<ScopeId>(m_names.size());
        m_names.emplace_back(name);
        m_flags.push_back(RunFlagsForScopeName(name));
        m_ids.emplace(std::string(name), id);
        return id;
    }

    std::optional<ScopeId> ScopeTable::Find(std::string_view name) const
    {
        std::shared_lock lock(m_mutex);
        if (const auto it = m_ids.find(name); it != m_ids.end()) return it->second;
        return std::nullopt;
    }

    std::string ScopeTable::Name(ScopeId id) const
    {
        std::shared_lock lock(m_mutex);
        return id < m_names.size() ? m_names[id] : std::string();
    }

    std::uint8_t ScopeTable::Flags(ScopeId id) const
    {
        std::shared_lock lock(m_mutex);
        return id < m_flags.size() ? m_flags[id] : static_cast<std::uint8_t>(kRunNone);
    }

    std::size_t ScopeTable::Size() const
    {
        std::shared_lock lock(m_mutex);
        return m_names.size();
    }

    ScopeMap::ScopeMap(const ScopeTable& scopes, std::vector<ScopeStyleRule> rules)
        : m_scopes(&scopes)
    {
        for (ScopeStyleRule& r : rules) m_rules.insert_or_assign(std::move(r.prefix), r.style);   // a repeated prefix: the last wins
        const std::size_t n = scopes.Size();
        m_lut.resize(n);
        m_resolved.assign(n, 1);
        for (std::size_t id = 0; id < n; ++id) m_lut[id] = Resolve(static_cast<ScopeId>(id));
    }

    ScopeStyle ScopeMap::Style(ScopeId id)
    {
        if (!m_scopes || id >= m_scopes->Size()) return m_default;   // a corrupt id never grows the table
        if (id >= m_lut.size())
        {
            m_lut.resize(static_cast<std::size_t>(id) + 1);
            m_resolved.resize(static_cast<std::size_t>(id) + 1, 0);
        }
        if (!m_resolved[id])
        {
            m_lut[id] = Resolve(id);
            m_resolved[id] = 1;
        }
        return m_lut[id];
    }

    ScopeStyle ScopeMap::Resolve(ScopeId id) const
    {
        if (id == 0) return m_default;
        std::string name = m_scopes->Name(id);
        for (;;)
        {
            if (const auto it = m_rules.find(name); it != m_rules.end()) return it->second;
            const std::size_t dot = name.rfind('.');
            if (dot == std::string::npos) return m_default;
            name.resize(dot);
        }
    }
}
