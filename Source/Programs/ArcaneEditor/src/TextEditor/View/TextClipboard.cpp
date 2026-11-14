#include "TextEditor/View/TextClipboard.hpp"

#include <imgui.h>

namespace Arcane::Editor
{
    namespace
    {
        struct Remembered
        {
            std::string              joined;
            std::vector<std::string> parts;
        };
        Remembered& Memory()
        {
            static Remembered m;
            return m;
        }
    }

    TextClipboard ImGuiTextClipboard()
    {
        return TextClipboard{
            [](const std::string& s) { ImGui::SetClipboardText(s.c_str()); },
            [] { const char* t = ImGui::GetClipboardText(); return std::string(t ? t : ""); },
        };
    }

    std::string NormalizeClipboardText(std::string text)
    {
        std::string out;
        out.reserve(text.size());
        for (std::size_t i = 0; i < text.size(); ++i)
        {
            if (text[i] == '\r')
            {
                out.push_back('\n');
                if (i + 1 < text.size() && text[i + 1] == '\n')
                    ++i;
            }
            else
                out.push_back(text[i]);
        }
        return out;
    }

    void CopyToClipboard(const TextClipboard& clipboard, const std::vector<std::string>& parts)
    {
        std::string joined;
        for (std::size_t i = 0; i < parts.size(); ++i)
        {
            if (i > 0)
                joined.push_back('\n');
            joined += parts[i];
        }
        Memory() = Remembered{ joined, parts };
        if (clipboard.set)
            clipboard.set(joined);
    }

    std::vector<std::string> PasteForCursors(const std::string& clip, std::size_t cursorCount)
    {
        if (cursorCount <= 1)
            return { clip };
        const Remembered& m = Memory();
        if (m.parts.size() == cursorCount && m.joined == clip)
            return m.parts;
        std::vector<std::string> lines;
        std::size_t start = 0;
        for (;;)
        {
            const std::size_t nl = clip.find('\n', start);
            if (nl == std::string::npos)
            {
                lines.push_back(clip.substr(start));
                break;
            }
            lines.push_back(clip.substr(start, nl - start));
            start = nl + 1;
        }
        if (!lines.empty() && lines.back().empty())
            lines.pop_back();
        if (lines.size() == cursorCount)
            return lines;
        return std::vector<std::string>(cursorCount, clip);
    }
}
