#pragma once

// A row's tokens -> spans to draw (spec s4.3, s4.5): runs resolved through
// the theme's ScopeMap, adjacent equal styles merged, and everything not
// (yet) tokenized -- a not-ready row, the tail of a partial row, the part of a
// capped row past the cap -- in the default style.

#include <Arcane/Modules/ArcaneTextApi.hpp>
#include <Arcane/Text/Syntax/Scope.hpp>
#include <Arcane/Text/Syntax/SyntaxTypes.hpp>

#include <cstdint>
#include <vector>

namespace Arcane::Text
{
    struct StyledSpan
    {
        std::uint32_t begin = 0;
        std::uint32_t end = 0;
        ScopeStyle style;   // hasColor false = the default text colour
    };

    ARC_TEXT_API void StyleLine(std::uint32_t lineBytes, const LineTokens* tokens, ScopeMap& styles, std::vector<StyledSpan>& out);
}
