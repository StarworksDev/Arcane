#pragma once

// Scopes (spec s4.3, s4.5): dotted TextMate-style names, interned once to a
// ScopeId so a token run carries 4 bytes, not a string. ScopeMap turns a
// theme's prefix rules into a flat ScopeId -> style table, resolved by the
// longest dotted prefix ("string.quoted.double.json" -> "string.quoted" ->
// "string").

#include <Arcane/Modules/ArcaneTextApi.hpp>
#include <Arcane/Text/Syntax/SyntaxTypes.hpp>

#include <cstdint>
#include <functional>
#include <optional>
#include <shared_mutex>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace Arcane::Text
{
    struct TransparentStringHash
    {
        using is_transparent = void;
        [[nodiscard]] std::size_t operator()(std::string_view s) const noexcept { return std::hash<std::string_view>{}(s); }
    };

    [[nodiscard]] ARC_TEXT_API std::uint8_t RunFlagsForScopeName(std::string_view name) noexcept;

    // Thread-safe: grammars intern while compiling (UI thread); the worker
    // only reads ids. Ids are never reused or removed.
    class ARC_TEXT_API ScopeTable
    {
    public:
        ScopeTable();
        [[nodiscard]] ScopeId Intern(std::string_view name);
        [[nodiscard]] std::optional<ScopeId> Find(std::string_view name) const;
        [[nodiscard]] std::string Name(ScopeId id) const;
        [[nodiscard]] std::uint8_t Flags(ScopeId id) const;
        [[nodiscard]] std::size_t Size() const;

    private:
        mutable std::shared_mutex m_mutex;
        std::vector<std::string> m_names;
        std::vector<std::uint8_t> m_flags;
        std::unordered_map<std::string, ScopeId, TransparentStringHash, std::equal_to<>> m_ids;
    };

    // Colour packed exactly like ImGui's IM_COL32 (R in bits 0-7, A in
    // 24-31), so the view hands it to ImDrawList unchanged; the library stays
    // ImGui-free.
    [[nodiscard]] constexpr std::uint32_t PackRgba(std::uint8_t r, std::uint8_t g, std::uint8_t b, std::uint8_t a) noexcept
    {
        return static_cast<std::uint32_t>(r) | (static_cast<std::uint32_t>(g) << 8) | (static_cast<std::uint32_t>(b) << 16)
             | (static_cast<std::uint32_t>(a) << 24);
    }

    struct ScopeStyle
    {
        std::uint32_t color = 0;
        bool hasColor = false;   // false: the default text colour
        bool italic = false;
        bool bold = false;
        bool operator==(const ScopeStyle&) const = default;
    };

    struct ScopeStyleRule
    {
        std::string prefix;      // "string.quoted"
        ScopeStyle style;
    };

    // UI-thread object. Built once per theme over every scope interned so far;
    // a scope interned later (a grammar loaded after the theme) resolves on
    // its first Style() call.
    class ARC_TEXT_API ScopeMap
    {
    public:
        ScopeMap() = default;
        ScopeMap(const ScopeTable& scopes, std::vector<ScopeStyleRule> rules);

        [[nodiscard]] ScopeStyle Style(ScopeId id);   // by value: a later call may grow the table
        [[nodiscard]] std::size_t RuleCount() const noexcept { return m_rules.size(); }

    private:
        [[nodiscard]] ScopeStyle Resolve(ScopeId id) const;

        const ScopeTable* m_scopes = nullptr;
        std::unordered_map<std::string, ScopeStyle, TransparentStringHash, std::equal_to<>> m_rules;
        std::vector<ScopeStyle> m_lut;
        std::vector<std::uint8_t> m_resolved;
        ScopeStyle m_default;
    };
}
