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
}
