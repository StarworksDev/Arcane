// TE7-2: editor.files.customEditors (text editor spec s5.6). Pure.
#include <catch2/catch_test_macros.hpp>

#include "Project/Openers/CustomEditors.hpp"

#include <string>
#include <vector>

using namespace Arcane::Editor::Openers;

TEST_CASE("CustomEditors: parse a valid list; format round-trips it", "[text-openers]")
{
    const char* json = R"([
        {"id":"vscode","name":"Visual Studio Code","exe":"C:\\VSC\\Code.exe","args":"-g \"{file}:{line}:{col}\""},
        {"id":"npp","exe":"notepad++.exe","args":"-n{line} \"{file}\""}
    ])";
    const CustomEditorList list = ParseCustomEditors(json);
    CHECK(list.problems.empty());
    REQUIRE(list.editors.size() == 2);
    CHECK(list.editors[0] == CustomEditor{ "vscode", "Visual Studio Code", "C:\\VSC\\Code.exe", "-g \"{file}:{line}:{col}\"" });
    CHECK(list.editors[1].name == "npp");   // a missing name falls back to the id
    const CustomEditorList again = ParseCustomEditors(FormatCustomEditors(list.editors));
    CHECK(again.problems.empty());
    CHECK(again.editors == list.editors);
    CHECK(FindCustomEditor(list.editors, "npp") == &list.editors[1]);
    CHECK(FindCustomEditor(list.editors, "gone") == nullptr);
    CHECK(CustomEditorIds(list.editors) == std::vector<std::string>{ "vscode", "npp" });
}

TEST_CASE("CustomEditors: empty text, a non-array and bad entries are reported, good entries kept", "[text-openers]")
{
    CHECK(ParseCustomEditors("").editors.empty());
    CHECK(ParseCustomEditors("").problems.empty());
    CHECK(ParseCustomEditors("[]").problems.empty());
    const CustomEditorList notArray = ParseCustomEditors("{\"id\":\"x\"}");
    REQUIRE(notArray.problems.size() == 1);
    CHECK(notArray.problems[0] == "editor.files.customEditors is not a JSON array");

    const CustomEditorList mixed = ParseCustomEditors(R"([
        {"id":"Bad Id","exe":"x.exe"},
        {"id":"ok","exe":"ok.exe"},
        {"id":"ok","exe":"twice.exe"},
        {"id":"noexe"},
        42
    ])");
    REQUIRE(mixed.editors.size() == 2);
    CHECK(mixed.editors[0].id == "ok");
    CHECK(mixed.editors[1].id == "noexe");   // kept (the page's half-filled entry), but reported
    REQUIRE(mixed.problems.size() == 4);
    CHECK(mixed.problems[0] == "editor.files.customEditors[0]: id 'Bad Id' must be lowercase letters, digits, '-' or '_'");
    CHECK(mixed.problems[1] == "editor.files.customEditors[2]: id 'ok' is used twice");
    CHECK(mixed.problems[2] == "editor.files.customEditors[3] (noexe): exe is empty");
    CHECK(mixed.problems[3] == "editor.files.customEditors[4] is not an object");
}

TEST_CASE("CustomEditors: minted ids are valid and unique; empty args mean the quoted file", "[text-openers]")
{
    std::vector<CustomEditor> existing;
    CHECK(MintCustomEditorId("Visual Studio Code", existing) == "visual-studio-code");
    CHECK(MintCustomEditorId("Notepad++", existing) == "notepad");
    CHECK(MintCustomEditorId("   ", existing) == "program");
    existing.push_back({ "code", "Code", "code.exe", "" });
    existing.push_back({ "code-2", "Code", "code2.exe", "" });
    CHECK(MintCustomEditorId("Code", existing) == "code-3");
    CHECK(EffectiveArgs(existing[0]) == "\"{file}\"");
    CHECK(EffectiveArgs(CustomEditor{ "x", "X", "x.exe", "-a {file}" }) == "-a {file}");
}

TEST_CASE("CustomEditors: invalid UTF-8 in a field formats without throwing and parses back with U+FFFD", "[text-openers]")
{
    const std::vector<CustomEditor> list{ { "bad", std::string("N\xC3x"), "C:/ed.exe", "" } };
    std::string text;
    REQUIRE_NOTHROW(text = FormatCustomEditors(list));
    const CustomEditorList again = ParseCustomEditors(text);
    REQUIRE(again.editors.size() == 1);
    CHECK(again.editors[0].name == std::string("N\xEF\xBF\xBD" "x"));
}
