#include "Project/Openers/OpenerId.hpp"

#include "TextEditor/Document/TextSniff.hpp"        // IsCppSourcePath (TE2-15): the one C/C++ list
#include <Arcane/Text/Syntax/LanguageOverrides.hpp>  // Text::NormaliseExtension (TE3-3)

#include <algorithm>
#include <cctype>

namespace Arcane::Editor::Openers
{
    namespace
    {
        constexpr std::string_view kCustomPrefix = "custom:";

        std::string_view Trim(std::string_view s)
        {
            while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) s.remove_prefix(1);
            while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.remove_suffix(1);
            return s;
        }

        std::string Lower(std::string_view s)
        {
            std::string out(s);
            for (char& c : out) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            return out;
        }

        bool IsGroupKey(std::string_view key)
        {
            return key == kGroupSource || key == kGroupText || key == kGroupAsset;
        }

        struct ParsedEntry
        {
            std::optional<OpenWithEntry> entry;
            std::string problem;
        };

        std::vector<ParsedEntry> ParseAll(std::string_view text)
        {
            std::vector<ParsedEntry> out;
            while (!text.empty())
            {
                const std::size_t semi = text.find(';');
                const std::string_view raw = Trim(text.substr(0, semi));
                text = semi == std::string_view::npos ? std::string_view() : text.substr(semi + 1);
                if (raw.empty())
                    continue;
                const std::size_t eq = raw.find('=');
                if (eq == std::string_view::npos)
                {
                    out.push_back({ std::nullopt, "'" + std::string(raw) + "' has no '='" });
                    continue;
                }
                const std::string key = NormaliseKey(raw.substr(0, eq));
                if (key.size() < 2)
                {
                    out.push_back({ std::nullopt, "'" + std::string(raw) + "' names no extension" });
                    continue;
                }
                const std::string_view value = Trim(raw.substr(eq + 1));
                const std::optional<OpenerId> opener = ParseOpenerId(value);
                if (!opener)
                {
                    out.push_back({ std::nullopt, "'" + std::string(raw) + "': '" + std::string(value) +
                                                  "' is not an opener (arcaneText, visualStudio, systemDefault, dedicated, custom:<id>)" });
                    continue;
                }
                out.push_back({ OpenWithEntry{ key, *opener }, {} });
            }
            return out;
        }

        const OpenWithEntry* Find(std::span<const OpenWithEntry> entries, std::string_view key)
        {
            for (auto it = entries.rbegin(); it != entries.rend(); ++it)   // last wins, like a re-set key
                if (it->key == key)
                    return &*it;
            return nullptr;
        }
    }

    std::string FormatOpenerId(const OpenerId& id)
    {
        switch (id.kind)
        {
            case OpenerKind::ArcaneText:    return "arcaneText";
            case OpenerKind::VisualStudio:  return "visualStudio";
            case OpenerKind::SystemDefault: return "systemDefault";
            case OpenerKind::Dedicated:     return "dedicated";
            case OpenerKind::Custom:        return std::string(kCustomPrefix) + id.custom;
        }
        return "arcaneText";
    }

    bool IsValidCustomId(std::string_view id)
    {
        if (id.empty())
            return false;
        const auto alnum = [](char c) { return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9'); };
        if (!alnum(id.front()))
            return false;
        return std::all_of(id.begin(), id.end(), [&](char c) { return alnum(c) || c == '-' || c == '_'; });
    }

    std::vector<std::string_view> PresetIds()
    {
        return { "vscode", "sublime", "notepadpp", "rider", "clion", "nvim-wt" };
    }

    bool IsPresetId(std::string_view id)
    {
        const std::vector<std::string_view> ids = PresetIds();
        return std::find(ids.begin(), ids.end(), id) != ids.end();
    }

    std::optional<OpenerId> ParseOpenerId(std::string_view text)
    {
        text = Trim(text);
        if (text == "arcaneText")    return OpenerId::ArcaneText();
        if (text == "visualStudio")  return OpenerId::VisualStudio();
        if (text == "systemDefault") return OpenerId::SystemDefault();
        if (text == "dedicated")     return OpenerId::Dedicated();
        if (text.starts_with(kCustomPrefix) && IsValidCustomId(text.substr(kCustomPrefix.size())))
            return OpenerId::Custom(std::string(text.substr(kCustomPrefix.size())));
        return std::nullopt;
    }

    bool IsSourceExtension(std::string_view extension)
    {
        const std::string ext = Arcane::Text::NormaliseExtension(extension);
        if (ext.size() < 2)
            return false;   // "" or "." -- no extension
        // CANON B18: TE2-15's list, asked through a stand-in file name.
        return IsCppSourcePath(std::filesystem::path("x") += ext);
    }

    std::string NormaliseKey(std::string_view key)
    {
        const std::string lower = Lower(Trim(key));
        return IsGroupKey(lower) ? lower : Arcane::Text::NormaliseExtension(lower);
    }

    std::string ExtensionOf(const std::filesystem::path& path)
    {
        const std::u8string ext = path.extension().u8string();
        return Arcane::Text::NormaliseExtension(std::string(ext.begin(), ext.end()));
    }

    std::vector<OpenWithEntry> ParseOpenWith(std::string_view text)
    {
        std::vector<OpenWithEntry> out;
        for (ParsedEntry& p : ParseAll(text))
        {
            if (!p.entry)
                continue;
            const auto it = std::find_if(out.begin(), out.end(), [&](const OpenWithEntry& e) { return e.key == p.entry->key; });
            if (it != out.end())
                it->opener = p.entry->opener;
            else
                out.push_back(std::move(*p.entry));
        }
        return out;
    }

    std::string FormatOpenWith(std::span<const OpenWithEntry> entries)
    {
        std::string out;
        for (const OpenWithEntry& e : entries)
        {
            if (!out.empty())
                out += ';';
            out += e.key;
            out += '=';
            out += FormatOpenerId(e.opener);
        }
        return out;
    }

    bool IsValidOpenWithKey(std::string_view key)
    {
        const std::string k = NormaliseKey(key);
        return k.size() >= 2 && k.find_first_of(";=/\\") == std::string::npos &&
               std::none_of(k.begin(), k.end(), [](char c) { return std::isspace(static_cast<unsigned char>(c)) != 0; });
    }

    std::string SetOpenWith(std::string_view text, std::string_view key, const std::optional<OpenerId>& opener)
    {
        std::vector<OpenWithEntry> v = ParseOpenWith(text);
        const std::string k = NormaliseKey(key);
        const auto it = std::find_if(v.begin(), v.end(), [&](const OpenWithEntry& e) { return e.key == k; });
        if (opener && opener->kind == OpenerKind::Custom && !IsValidCustomId(opener->custom))
            return FormatOpenWith(v);   // a malformed custom id is refused: the map is returned unchanged
        if (!opener)
        {
            if (it != v.end())
                v.erase(it);
        }
        else if (it != v.end())
            it->opener = *opener;
        else if (IsValidOpenWithKey(k))
            v.push_back({ k, *opener });
        return FormatOpenWith(v);
    }

    std::vector<std::string> ValidateOpenWith(std::string_view text)
    {
        std::vector<std::string> out;
        for (const ParsedEntry& p : ParseAll(text))
            if (!p.entry)
                out.push_back(p.problem);
        return out;
    }

    FileGroup GroupOf(const std::filesystem::path& path, const FileFacts& facts)
    {
        if (facts.hasDedicatedEditor)
            return FileGroup::Asset;
        if (IsSourceExtension(ExtensionOf(path)))
            return FileGroup::Source;
        return facts.isText ? FileGroup::Text : FileGroup::Binary;
    }

    Resolution ResolveOpener(const std::filesystem::path& path, const FileFacts& facts,
                             std::span<const OpenWithEntry> openWith, std::span<const std::string> customIds,
                             const std::optional<OpenerId>& explicitOpener)
    {
        Resolution r;
        const std::string ext = ExtensionOf(path);
        const auto usable = [&](const OpenerId& id, std::string_view from) {
            if (id.kind == OpenerKind::Dedicated && !facts.hasDedicatedEditor)
            {
                r.skipped.push_back(std::string(from) + "=dedicated: no Arcane editor opens " +
                                    (ext.empty() ? std::string("this file") : ext + " files"));
                return false;
            }
            if (id.kind == OpenerKind::Custom &&
                std::find(customIds.begin(), customIds.end(), id.custom) == customIds.end())
            {
                r.skipped.push_back(std::string(from) + "=custom:" + id.custom +
                                    ": no such entry in editor.files.customEditors");
                return false;
            }
            return true;
        };

        if (explicitOpener && usable(*explicitOpener, "Open With"))
        {
            r.opener = *explicitOpener;
            r.reason = ResolveReason::Explicit;
            return r;
        }
        if (facts.openInTextDocument)
        {
            r.opener = OpenerId::ArcaneText();
            r.reason = ResolveReason::AlreadyOpen;
            return r;
        }
        if (!ext.empty())
            if (const OpenWithEntry* e = Find(openWith, ext); e && usable(e->opener, ext))
            {
                r.opener = e->opener;
                r.reason = ResolveReason::Extension;
                r.matchedKey = ext;
                return r;
            }

        const FileGroup group = GroupOf(path, facts);
        const std::string_view groupKey = group == FileGroup::Source ? kGroupSource
                                        : group == FileGroup::Text   ? kGroupText
                                        : group == FileGroup::Asset  ? kGroupAsset
                                                                     : std::string_view{};
        if (!groupKey.empty())
            if (const OpenWithEntry* e = Find(openWith, groupKey); e && usable(e->opener, groupKey))
            {
                r.opener = e->opener;
                r.reason = ResolveReason::Group;
                r.matchedKey = std::string(groupKey);
                return r;
            }

        r.reason = ResolveReason::BuiltInDefault;
        switch (group)
        {
            case FileGroup::Source: r.opener = BuiltInSourceOpener();     break;   // rev 3: platform default
            case FileGroup::Asset:  r.opener = OpenerId::Dedicated();     break;
            case FileGroup::Text:   r.opener = OpenerId::ArcaneText();    break;
            case FileGroup::Binary: r.opener = OpenerId::SystemDefault(); break;
        }
        return r;
    }

    std::string_view OpenerDisplayName(OpenerKind kind)
    {
        switch (kind)
        {
            case OpenerKind::ArcaneText:    return "Arcane Text Editor";
            case OpenerKind::VisualStudio:  return "Visual Studio";
            case OpenerKind::SystemDefault: return "System default";
            case OpenerKind::Custom:        return "Custom program";
            case OpenerKind::Dedicated:     return "Arcane editor";
        }
        return "Arcane Text Editor";
    }
}
