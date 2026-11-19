#pragma once

// editor.files.customEditors (text editor spec s5.6): the user's own
// programs, a JSON array of {id, name, exe, args} held in one string setting
// (the settings system has no list type; editor.text.vim.remaps does the
// same). Pure; nlohmann/json.

#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace Arcane::Editor::Openers
{
    struct CustomEditor
    {
        std::string id;     // [a-z0-9][a-z0-9_-]*: "custom:<id>" in editor.files.openWith
        std::string name;   // what the menus show
        std::string exe;    // an absolute path, or a bare program name looked up on PATH
        std::string args;   // the template: {file} {line} {col} {project} {solution}; empty = "{file}" quoted
        friend bool operator==(const CustomEditor&, const CustomEditor&) = default;
    };

    struct CustomEditorList
    {
        std::vector<CustomEditor> editors;   // the usable entries, in order (an entry with an empty exe is kept, and reported)
        std::vector<std::string>  problems;  // one line per rejected or incomplete entry (Problems rows, the Open With page)
    };

    [[nodiscard]] CustomEditorList ParseCustomEditors(std::string_view json);
    [[nodiscard]] std::string FormatCustomEditors(std::span<const CustomEditor> editors);
    [[nodiscard]] const CustomEditor* FindCustomEditor(std::span<const CustomEditor> editors, std::string_view id);
    [[nodiscard]] std::vector<std::string> CustomEditorIds(std::span<const CustomEditor> editors);
    // "Visual Studio Code" -> "visual-studio-code"; "-2", "-3"... when taken; "program" when nothing is left.
    [[nodiscard]] std::string MintCustomEditorId(std::string_view name, std::span<const CustomEditor> existing);
    // `editor.args`, or "\"{file}\"" when empty -- an entry always receives the file.
    [[nodiscard]] std::string EffectiveArgs(const CustomEditor& editor);
}
