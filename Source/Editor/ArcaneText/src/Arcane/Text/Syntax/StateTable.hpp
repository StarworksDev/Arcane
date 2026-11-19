#pragma once

// The tokenizer's state at a line boundary is the stack of open regions
// (spec s4.3). Stacks are interned to small StateIds so a cache entry stores
// 4 bytes and "converged?" is an integer compare. One table per highlight
// session (HighlightCache), shared with that session's worker jobs, so it is
// thread-safe; ids are never reused.

#include <Arcane/Modules/ArcaneTextApi.hpp>
#include <Arcane/Text/Syntax/SyntaxTypes.hpp>

#include <Arcane/Core/Constant.hpp>

#include <cstdint>
#include <shared_mutex>
#include <span>
#include <unordered_map>
#include <vector>

namespace Arcane::Text
{
    struct StateFrame
    {
        const CompiledGrammar* grammar = nullptr;   // the grammar owning `rule` (the root or an embedded one)
        std::uint32_t rule = 0;                     // an open Region rule of that grammar
        bool operator==(const StateFrame&) const = default;
    };

    ARC_CONSTANT("sentinel, not a tunable: a StateId no StateTable ever issues (worker 'no cached start' marker)")
    inline constexpr StateId kNoState = ~StateId{ 0 };

    class ARC_TEXT_API StateTable
    {
    public:
        ARC_CONSTANT("table contract: the empty stack, the grammar's root state, is always id 0")
        static constexpr StateId kRoot = 0;

        StateTable();
        [[nodiscard]] StateId Intern(std::span<const StateFrame> frames);
        [[nodiscard]] std::vector<StateFrame> Frames(StateId id) const;
        [[nodiscard]] std::size_t Size() const;

    private:
        struct Hash
        {
            std::size_t operator()(const std::vector<StateFrame>& s) const noexcept;
        };

        mutable std::shared_mutex m_mutex;
        std::vector<std::vector<StateFrame>> m_stacks;
        std::unordered_map<std::vector<StateFrame>, StateId, Hash> m_ids;
    };
}
