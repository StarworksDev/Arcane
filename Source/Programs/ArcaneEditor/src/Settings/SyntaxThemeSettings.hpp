#pragma once

// The `.arctheme` `syntax` block (text editor spec s4.5): scope prefix ->
// colour (a "#rrggbb[aa]" literal or a palette token "editor.theme.<field>")
// and style. Applying a theme stores its block, as canonical JSON, in
// editor.theme.syntax.rules (Hidden; machine-wide like the palette); "" means
// the built-in syntax colours (TE3-6), which use palette tokens only.

#include <imgui.h>

#include <expected>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace Arcane::Editor
{
    struct EditorSyntaxThemeSettings
    {
        std::string rules;   // canonical JSON of the active theme's `syntax` object; "" = built-in
    };

    struct SyntaxThemeEntry
    {
        std::string prefix;      // "string.quoted"
        std::string token;       // "editor.theme.textDim" when the colour is a palette token; "" for a literal
        ImVec4 color{};          // the literal (display sRGB) when token is empty
        bool italic = false;
        bool bold = false;
    };

    // `json` is a `syntax` object's text; "" parses to an empty list. Errors
    // name the offending key.
    [[nodiscard]] std::expected<std::vector<SyntaxThemeEntry>, std::string> ParseSyntaxThemeJson(std::string_view json);
    // Canonical compact JSON, entry order kept, colours as "#rrggbbaa",
    // false styles omitted.
    [[nodiscard]] std::string SyntaxThemeJson(std::span<const SyntaxThemeEntry> entries);
}
