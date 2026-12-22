#pragma once

// The search limits every text-editor search runs under, from the published
// editor.text.* settings (spec s4.2: bounded everywhere).

#include <Arcane/Text/Core/TextSearch.hpp>
#include "TextEditor/TextSettings.hpp"

namespace Arcane::Editor
{
    [[nodiscard]] inline Text::SearchLimits SearchLimitsFromSettings(const TextSettings& s)
    {
        Text::SearchLimits l;
        l.regex.matchLimit = static_cast<std::uint32_t>(s.regexMatchLimit);
        l.regex.depthLimit = static_cast<std::uint32_t>(s.regexDepthLimit);
        l.lineWindowBytes = static_cast<std::uint64_t>(s.longLineMaxBytes);
        l.multilineMaxBytes = static_cast<std::uint64_t>(s.multilineSearchMaxMB) << 20;
        l.countSliceBytes = static_cast<std::uint64_t>(s.searchCountSliceBytes);
        return l;
    }
}
