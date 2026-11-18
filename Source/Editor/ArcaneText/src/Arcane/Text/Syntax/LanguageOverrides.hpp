#pragma once

// editor.text.languageByExtension (spec s4.1): the language picker's choice,
// remembered per extension, as ".ext=Grammar Name;..." (one string cvar; the
// settings system has no map type). Extensions are lowercase with a leading
// dot; grammar names are kept verbatim (they may contain spaces).

#include <Arcane/Modules/ArcaneTextApi.hpp>

#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace Arcane::Text
{
    struct LanguageOverride
    {
        std::string extension;   // ".cfg"
        std::string grammar;     // "INI"
    };

    [[nodiscard]] ARC_TEXT_API std::vector<LanguageOverride> ParseLanguageOverrides(std::string_view text);
    [[nodiscard]] ARC_TEXT_API std::string FormatLanguageOverrides(std::span<const LanguageOverride> overrides);
    // Returns `text` with `extension` mapped to `grammar` (replacing an
    // existing entry in place, else appended); an empty grammar removes it.
    [[nodiscard]] ARC_TEXT_API std::string SetLanguageOverride(std::string_view text, std::string_view extension, std::string_view grammar);
    [[nodiscard]] ARC_TEXT_API std::string NormaliseExtension(std::string_view extension);
}
