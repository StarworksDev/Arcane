#include "Settings/SyntaxThemeSettings.hpp"

#include "Settings/EditorThemeSettings.hpp"
#include "Settings/ThemePresets.hpp"

#include <Arcane/Config/Settings.hpp>
#include <Arcane/Reflection.hpp>

#include <Json.hpp>

#include <cctype>

namespace Arcane::Editor
{
    ARC_REFLECT_TYPE(EditorSyntaxThemeSettings)
        ARC_REFLECT_TYPE_ATTR(Settings, "editor.theme.syntax", SettingScope::PreferencesMachine, ApplyMode::Live, Audience::Editor)
        ARC_REFLECT_FIELD(EditorSyntaxThemeSettings, rules)
            ARC_REFLECT_ATTR(DisplayName, "Syntax colours") ARC_REFLECT_ATTR(Flags, CVarFlags::Hidden)
            ARC_REFLECT_ATTR(Keywords, "highlight theme scope colour arctheme text editor")
            ARC_REFLECT_ATTR(Tooltip, "The applied theme's syntax block (scope prefix to colour and style), written when "
                                      "a theme is applied or imported. Empty uses the built-in syntax colours.")
    ARC_END_REFLECT_TYPE()

    ARC_SETTINGS(EditorSyntaxThemeSettings);

    namespace
    {
        bool ValidPrefix(std::string_view s)
        {
            if (s.empty() || s.front() == '.' || s.back() == '.') return false;
            char prev = '\0';
            for (const char c : s)
            {
                const bool word = std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '-' || c == '+';
                if (!word && c != '.') return false;
                if (c == '.' && prev == '.') return false;
                prev = c;
            }
            return true;
        }

        bool KnownToken(std::string_view token)
        {
            constexpr std::string_view kPrefix = "editor.theme.";
            if (!token.starts_with(kPrefix)) return false;
            const std::string_view field = token.substr(kPrefix.size());
            for (const ThemeToken& t : kThemeTokens)
                if (t.field == field) return true;
            return false;
        }
    }

    std::expected<std::vector<SyntaxThemeEntry>, std::string> ParseSyntaxThemeJson(std::string_view json)
    {
        std::vector<SyntaxThemeEntry> out;
        if (json.empty()) return out;
        const nlohmann::ordered_json doc = nlohmann::ordered_json::parse(json, nullptr, /*allow_exceptions*/ false);
        if (doc.is_discarded() || !doc.is_object()) return std::unexpected(std::string("\"syntax\" must be a JSON object"));
        for (auto it = doc.begin(); it != doc.end(); ++it)
        {
            const std::string& key = it.key();
            if (!ValidPrefix(key)) return std::unexpected("\"" + key + "\" is not a scope prefix (dotted words)");
            if (!it->is_object()) return std::unexpected("\"" + key + "\" must be an object");
            SyntaxThemeEntry e;
            e.prefix = key;
            bool haveColor = false;
            for (auto f = it->begin(); f != it->end(); ++f)
            {
                if (f.key() == "color")
                {
                    if (!f->is_string()) return std::unexpected("\"" + key + "\".color must be a string");
                    const std::string c = f->get<std::string>();
                    if (c.starts_with('#'))
                    {
                        const std::optional<ImVec4> v = ParseHexColor(c);
                        if (!v) return std::unexpected("\"" + key + "\".color: expected \"#rrggbb\" or \"#rrggbbaa\"");
                        e.color = *v;
                    }
                    else
                    {
                        if (!KnownToken(c)) return std::unexpected("\"" + key + "\".color: \"" + c + "\" is not a theme token");
                        e.token = c;
                    }
                    haveColor = true;
                }
                else if (f.key() == "italic" || f.key() == "bold")
                {
                    if (!f->is_boolean()) return std::unexpected("\"" + key + "\"." + f.key() + " must be true or false");
                    (f.key() == "italic" ? e.italic : e.bold) = f->get<bool>();
                }
                else
                    return std::unexpected("\"" + key + "\": unknown key \"" + f.key() + "\"");
            }
            if (!haveColor) return std::unexpected("\"" + key + "\" has no \"color\"");
            out.push_back(std::move(e));
        }
        return out;
    }

    std::string SyntaxThemeJson(std::span<const SyntaxThemeEntry> entries)
    {
        nlohmann::ordered_json doc = nlohmann::ordered_json::object();
        for (const SyntaxThemeEntry& e : entries)
        {
            nlohmann::ordered_json v = nlohmann::ordered_json::object();
            v["color"] = e.token.empty() ? FormatHexColor(e.color) : e.token;
            if (e.italic) v["italic"] = true;
            if (e.bold) v["bold"] = true;
            doc[e.prefix] = std::move(v);
        }
        return doc.dump();
    }

    namespace
    {
        SyntaxThemeEntry Tok(std::string_view prefix, std::string_view field, bool italic = false, bool bold = false)
        {
            SyntaxThemeEntry e;
            e.prefix = std::string(prefix);
            e.token = "editor.theme." + std::string(field);
            e.italic = italic;
            e.bold = bold;
            return e;
        }

        const std::vector<SyntaxThemeEntry>& BuiltIn()
        {
            static const std::vector<SyntaxThemeEntry> entries = {
                Tok("comment", "textDim", true),
                Tok("string", "amberLight"),
                Tok("constant", "amber"),
                Tok("constant.numeric", "amber"),
                Tok("constant.language", "accentHovered"),
                Tok("keyword", "accentHovered"),
                Tok("storage", "accentHovered"),
                Tok("entity.name", "accentHovered"),
                Tok("entity.name.function", "text", false, true),
                Tok("entity.name.section", "accent", false, true),
                Tok("entity.other.attribute-name", "amber"),
                Tok("meta.preprocessor", "accent"),
                Tok("meta.attribute", "accent"),
                Tok("markup.heading", "accent", false, true),
                Tok("markup.bold", "text", false, true),
                Tok("markup.italic", "text", true),
                Tok("markup.raw", "amberLight"),
                Tok("markup.fenced_code", "amberLight"),
                Tok("markup.quote", "textDim"),
                Tok("markup.list", "textDim"),
                Tok("markup.underline.link", "accentHovered"),
                Tok("markup.log.level.trace", "textDim"),
                Tok("markup.log.level.debug", "textDim"),
                Tok("markup.log.level.info", "text"),
                Tok("markup.log.level.warning", "warning"),
                Tok("markup.log.level.error", "error"),
                Tok("markup.log.level.critical", "error", false, true),
                Tok("markup.log.message.warning", "warning"),
                Tok("markup.log.message.error", "error"),
                Tok("markup.log.message.critical", "error"),
                Tok("constant.other.timestamp.log", "textDim"),
                Tok("entity.name.logger.log", "textDim"),
                Tok("entity.name.tag.log", "accentHovered"),
                Tok("invalid", "error"),
            };
            return entries;
        }

        ImVec4 TokenColor(std::string_view token, const Theme::Palette& palette)
        {
            // ResolveSyntaxTheme is public, so a hand-built entry can carry any
            // token: the same prefix guard KnownToken applies, and anything that
            // fails it (or names no palette field) resolves to palette.text.
            constexpr std::string_view kPrefix = "editor.theme.";
            if (!token.starts_with(kPrefix)) return palette.text;
            const std::string_view field = token.substr(kPrefix.size());
            for (const ThemeToken& t : kThemeTokens)
                if (t.field == field) return palette.*(t.palette);
            return palette.text;
        }
    }

    std::span<const SyntaxThemeEntry> BuiltInSyntaxTheme() { return BuiltIn(); }

    std::vector<Arcane::Text::ScopeStyleRule> ResolveSyntaxTheme(std::span<const SyntaxThemeEntry> entries,
                                                                const Theme::Palette& palette)
    {
        std::vector<Arcane::Text::ScopeStyleRule> rules;
        rules.reserve(entries.size());
        for (const SyntaxThemeEntry& e : entries)
        {
            Arcane::Text::ScopeStyle s;
            s.color = ImGui::ColorConvertFloat4ToU32(e.token.empty() ? e.color : TokenColor(e.token, palette));
            s.hasColor = true;
            s.italic = e.italic;
            s.bold = e.bold;
            rules.push_back({ e.prefix, s });
        }
        return rules;
    }

    std::vector<Arcane::Text::ScopeStyleRule> ActiveSyntaxRules(std::string_view rulesJson, const Theme::Palette& palette)
    {
        if (!rulesJson.empty())
            if (const auto entries = ParseSyntaxThemeJson(rulesJson)) return ResolveSyntaxTheme(*entries, palette);
        return ResolveSyntaxTheme(BuiltIn(), palette);
    }
}
