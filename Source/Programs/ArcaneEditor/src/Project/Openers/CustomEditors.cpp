#include "Project/Openers/CustomEditors.hpp"

#include "Project/Openers/OpenerId.hpp"   // IsValidCustomId

#include <Json.hpp>

#include <algorithm>
#include <cctype>

namespace Arcane::Editor::Openers
{
    namespace
    {
        bool AllSpace(std::string_view s)
        {
            return std::all_of(s.begin(), s.end(), [](char c) { return std::isspace(static_cast<unsigned char>(c)) != 0; });
        }
    }

    CustomEditorList ParseCustomEditors(std::string_view json)
    {
        CustomEditorList out;
        if (AllSpace(json))
            return out;
        const nlohmann::json doc = nlohmann::json::parse(json.begin(), json.end(), nullptr, false);
        if (doc.is_discarded() || !doc.is_array())
        {
            out.problems.push_back("editor.files.customEditors is not a JSON array");
            return out;
        }
        std::size_t index = 0;
        for (const nlohmann::json& item : doc)
        {
            const std::string where = "editor.files.customEditors[" + std::to_string(index++) + "]";
            if (!item.is_object())
            {
                out.problems.push_back(where + " is not an object");
                continue;
            }
            const auto str = [&](const char* key) -> std::string {
                const auto it = item.find(key);
                return it != item.end() && it->is_string() ? it->get<std::string>() : std::string();
            };
            CustomEditor e{ str("id"), str("name"), str("exe"), str("args") };
            if (!IsValidCustomId(e.id))
            {
                out.problems.push_back(where + ": id '" + e.id + "' must be lowercase letters, digits, '-' or '_'");
                continue;
            }
            if (FindCustomEditor(out.editors, e.id))
            {
                out.problems.push_back(where + ": id '" + e.id + "' is used twice");
                continue;
            }
            if (AllSpace(e.exe))   // kept: a half-filled entry on the Open With page; launching it says "names no program"
                out.problems.push_back(where + " (" + e.id + "): exe is empty");
            if (e.name.empty())
                e.name = e.id;
            out.editors.push_back(std::move(e));
        }
        return out;
    }

    std::string FormatCustomEditors(std::span<const CustomEditor> editors)
    {
        nlohmann::json arr = nlohmann::json::array();
        for (const CustomEditor& e : editors)
            arr.push_back({ { "id", e.id }, { "name", e.name }, { "exe", e.exe }, { "args", e.args } });
        return arr.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace);   // invalid UTF-8 becomes U+FFFD, never a throw (R3-14)
    }

    const CustomEditor* FindCustomEditor(std::span<const CustomEditor> editors, std::string_view id)
    {
        const auto it = std::find_if(editors.begin(), editors.end(), [&](const CustomEditor& e) { return e.id == id; });
        return it == editors.end() ? nullptr : &*it;
    }

    std::vector<std::string> CustomEditorIds(std::span<const CustomEditor> editors)
    {
        std::vector<std::string> out;
        out.reserve(editors.size());
        for (const CustomEditor& e : editors)
            out.push_back(e.id);
        return out;
    }

    std::string MintCustomEditorId(std::string_view name, std::span<const CustomEditor> existing)
    {
        std::string base;
        for (const char raw : name)
        {
            const char c = static_cast<char>(std::tolower(static_cast<unsigned char>(raw)));
            const bool keep = (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9');
            if (keep)
                base.push_back(c);
            else if (!base.empty() && base.back() != '-')
                base.push_back('-');
        }
        while (!base.empty() && base.back() == '-')
            base.pop_back();
        if (base.empty())
            base = "program";
        if (!FindCustomEditor(existing, base))
            return base;
        for (int n = 2;; ++n)
        {
            const std::string candidate = base + "-" + std::to_string(n);
            if (!FindCustomEditor(existing, candidate))
                return candidate;
        }
    }

    std::string EffectiveArgs(const CustomEditor& editor)
    {
        return AllSpace(editor.args) ? std::string("\"{file}\"") : editor.args;
    }
}
