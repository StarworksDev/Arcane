#pragma once

// The text editor's clipboard (spec s5.1, s7). A copy with several selections
// stores ONE ENTRY PER CURSOR: the OS clipboard gets them joined by LF, and the
// parts are remembered process-wide, so a paste into any text document with
// the same cursor count distributes them (Sublime). A clipboard copied
// elsewhere with exactly one line per cursor distributes too.

#include <cstddef>
#include <functional>
#include <string>
#include <vector>

namespace Arcane::Editor
{
    struct TextClipboard
    {
        std::function<void(const std::string&)> set;
        std::function<std::string()>            get;
    };
    [[nodiscard]] TextClipboard ImGuiTextClipboard();   // ImGui::SetClipboardText / GetClipboardText

    [[nodiscard]] std::string NormalizeClipboardText(std::string text);   // CRLF and lone CR -> LF (the rope stores LF)
    void CopyToClipboard(const TextClipboard& clipboard, const std::vector<std::string>& parts);
    [[nodiscard]] std::vector<std::string> PasteForCursors(const std::string& normalizedClip, std::size_t cursorCount);
}
