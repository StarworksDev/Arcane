#include <Arcane/Text/Syntax/LanguageOverrides.hpp>

#include <algorithm>
#include <cctype>

namespace Arcane::Text
{
    namespace
    {
        std::string_view Trim(std::string_view s)
        {
            while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) s.remove_prefix(1);
            while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.remove_suffix(1);
            return s;
        }
    }

    std::string NormaliseExtension(std::string_view extension)
    {
        std::string out(Trim(extension));
        std::transform(out.begin(), out.end(), out.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        if (!out.empty() && out.front() != '.') out.insert(out.begin(), '.');
        return out;
    }

    std::vector<LanguageOverride> ParseLanguageOverrides(std::string_view text)
    {
        std::vector<LanguageOverride> out;
        while (!text.empty())
        {
            const std::size_t semi = text.find(';');
            const std::string_view entry = text.substr(0, semi);
            text = semi == std::string_view::npos ? std::string_view() : text.substr(semi + 1);
            const std::size_t eq = entry.find('=');
            if (eq == std::string_view::npos) continue;
            const std::string ext = NormaliseExtension(entry.substr(0, eq));
            const std::string_view grammar = Trim(entry.substr(eq + 1));
            if (ext.size() < 2 || grammar.empty()) continue;
            out.push_back({ ext, std::string(grammar) });
        }
        return out;
    }

    std::string FormatLanguageOverrides(std::span<const LanguageOverride> overrides)
    {
        std::string out;
        for (const LanguageOverride& o : overrides)
        {
            if (!out.empty()) out += ';';
            out += o.extension;
            out += '=';
            out += o.grammar;
        }
        return out;
    }

    std::string SetLanguageOverride(std::string_view text, std::string_view extension, std::string_view grammar)
    {
        std::vector<LanguageOverride> v = ParseLanguageOverrides(text);
        const std::string ext = NormaliseExtension(extension);
        if (ext.size() < 2) return FormatLanguageOverrides(v);   // Parse's own rule: no extension, no entry (never a dead "=X")
        const auto it = std::find_if(v.begin(), v.end(), [&](const LanguageOverride& o) { return o.extension == ext; });
        const std::string name(Trim(grammar));
        if (name.empty())
        {
            if (it != v.end()) v.erase(it);
        }
        else if (it != v.end())
            it->grammar = name;
        else
            v.push_back({ ext, name });
        return FormatLanguageOverrides(v);
    }
}
