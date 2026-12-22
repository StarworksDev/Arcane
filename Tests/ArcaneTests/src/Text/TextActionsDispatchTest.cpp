// TE4-24 (spec s7, s2.1, s3.2): each fired text.* row runs its command once,
// on the view, through TextCommands; the cursor limit asks first. Rows whose
// target is a later task (find bar, folds, go to line, brackets, bookmarks,
// column select) are registered but not dispatched yet; their tests come with
// those tasks.
#include <catch2/catch_test_macros.hpp>
#include "Helpers/SettingsSweep.hpp"
#include "Helpers/TestEnvironment.hpp"
#include "Input/EditorActionTable.hpp"
#include "Input/EditorActions.hpp"
#include "TextEditor/Document/TextDocument.hpp"
#include "TextEditor/TextActions.hpp"
#include "TextEditor/View/TextSyntaxService.hpp"
#include <Arcane/Config/CVarRegistry.hpp>
#include <Arcane/Input/InputSnapshot.hpp>
#include <Arcane/Text/Syntax/HighlightWorker.hpp>
#include <imgui.h>
#include <filesystem>
#include <fstream>
#include <functional>
#include <initializer_list>
#include <vector>

using namespace Arcane;
using Editor::TextAction;

namespace
{
    struct Recorder final : Editor::TextActionTarget
    {
        std::vector<TextAction> ran;
        void RunTextAction(TextAction a) override { ran.push_back(a); }
    };

    std::unique_ptr<Editor::TextDocument> OpenText(const std::filesystem::path& path, std::string_view text,
                                                   Editor::TextDocumentServices services = {})
    {
        { std::ofstream(path, std::ios::binary) << text; }
        std::string error;
        auto doc = Editor::TextDocument::Open(path, std::move(services), error);
        INFO(error);
        REQUIRE(doc);
        return doc;
    }

    std::string TextOf(Editor::TextDocument& doc) { return doc.Buffer().Text().ToString(); }
}

TEST_CASE("Text actions: dispatch runs each fired row once, with exact modifiers", "[text-actions]")
{
    CVarRegistry reg;
    Editor::EditorActions actions(reg);
    Editor::RegisterEditorActions(actions);
    ImGuiContext* prev = ImGui::GetCurrentContext();
    ImGuiContext* ctx = ImGui::CreateContext();
    ImGui::SetCurrentContext(ctx);
    ImGuiIO& io = ImGui::GetIO();
    io.DisplaySize = ImVec2(800, 600);
    io.IniFilename = nullptr;
    unsigned char* px = nullptr; int w = 0, h = 0;
    io.Fonts->GetTexDataAsRGBA32(&px, &w, &h);
    Recorder rec;
    const auto frame = [&](bool dispatch)
    {
        InputSnapshot s;
        Editor::ActionFrameInput in; in.snap = &s; in.dt = 1.0 / 60.0;
        actions.BeginFrame(in);
        io.DeltaTime = 1.0f / 60.0f;
        ImGui::NewFrame();
        if (dispatch) Editor::DispatchTextActions(actions, rec);
        ImGui::Render();
    };
    const auto press = [&](std::initializer_list<ImGuiKey> mods, ImGuiKey key)
    {
        rec.ran.clear();
        for (const ImGuiKey m : mods) io.AddKeyEvent(m, true);
        io.AddKeyEvent(key, true);
        frame(true);
        io.AddKeyEvent(key, false);
        for (const ImGuiKey m : mods) io.AddKeyEvent(m, false);
        frame(false);
        return rec.ran;
    };
    frame(false);
    CHECK(press({ ImGuiMod_Ctrl }, ImGuiKey_D) == std::vector<TextAction>{ TextAction::AddNextMatch });
    CHECK(press({ ImGuiMod_Ctrl, ImGuiMod_Shift }, ImGuiKey_D) == std::vector<TextAction>{ TextAction::DuplicateLine });
    CHECK(press({}, ImGuiKey_Home) == std::vector<TextAction>{ TextAction::LineStart });
    CHECK(press({ ImGuiMod_Shift }, ImGuiKey_Home) == std::vector<TextAction>{ TextAction::SelectLineStart });
    CHECK(press({}, ImGuiKey_Tab) == std::vector<TextAction>{ TextAction::Indent });
    CHECK(press({ ImGuiMod_Shift }, ImGuiKey_Tab) == std::vector<TextAction>{ TextAction::Outdent });
    CHECK(press({}, ImGuiKey_F3) == std::vector<TextAction>{ TextAction::FindNext });
    CHECK(press({ ImGuiMod_Ctrl, ImGuiMod_Shift }, ImGuiKey_LeftBracket) == std::vector<TextAction>{ TextAction::Fold });
    CHECK(press({ ImGuiMod_Ctrl }, ImGuiKey_LeftBracket) == std::vector<TextAction>{ TextAction::OutdentAlt });
    CHECK(press({ ImGuiMod_Ctrl, ImGuiMod_Alt }, ImGuiKey_UpArrow) == std::vector<TextAction>{ TextAction::AddCursorAbove });
    CHECK(press({ ImGuiMod_Ctrl, ImGuiMod_Shift, ImGuiMod_Alt }, ImGuiKey_DownArrow) == std::vector<TextAction>{ TextAction::ColumnSelectDown });
    CHECK(press({ ImGuiMod_Ctrl }, ImGuiKey_Slash) == std::vector<TextAction>{ TextAction::ToggleLineComment });
    CHECK(press({ ImGuiMod_Alt }, ImGuiKey_F3) == std::vector<TextAction>{ TextAction::SelectAllMatches });
    CHECK(press({}, ImGuiKey_A).empty());                        // a typed letter is text, not an action
    CHECK(press({}, ImGuiKey_LeftArrow).empty());                // plain arrows stay the view's
    ImGui::DestroyContext(ctx);
    ImGui::SetCurrentContext(prev);
}

TEST_CASE("Text actions: a text document runs its rows on its view", "[text-actions]")
{
    Test::TempDir dir("te4_actions_doc");
    auto doc = OpenText(dir.path / "a.txt", "foo x foo\nbar\n  baz\nqux\n");
    Text::SelectionSet& sels = doc->View().Selections();
    sels.SetSingle(1, 1);
    doc->RunTextAction(TextAction::AddNextMatch);                // selects "foo"
    doc->RunTextAction(TextAction::AddNextMatch);                // adds the second "foo"
    CHECK(sels.Size() == 2);
    sels.SetSingle(10, 10);                                      // on "bar"
    doc->RunTextAction(TextAction::DuplicateLine);
    CHECK(TextOf(*doc) == "foo x foo\nbar\nbar\n  baz\nqux\n");
    doc->Buffer().Undo(sels);                                    // the duplicate is one undo step
    CHECK(TextOf(*doc) == "foo x foo\nbar\n  baz\nqux\n");
    sels.SetSingle(0, 0);
    doc->RunTextAction(TextAction::DocumentEnd);
    CHECK(sels.Primary().head == doc->Buffer().Text().Size());
    doc->RunTextAction(TextAction::SelectLineStart);
    CHECK_FALSE(sels.Primary().Empty());
    doc->RunTextAction(TextAction::DocumentStart);
    CHECK(sels.Primary().head == 0);
    doc->RunTextAction(TextAction::SelectLine);
    CHECK_FALSE(sels.Primary().Empty());                         // the whole row is selected
    // Zoom
    const float zoom0 = doc->View().Zoom();
    doc->RunTextAction(TextAction::ZoomIn);
    CHECK(doc->View().Zoom() > zoom0);
    doc->RunTextAction(TextAction::ZoomReset);
    CHECK(doc->View().Zoom() == 1.0f);
    // Rows whose target is a later task: nothing happens and nothing crashes.
    for (const Editor::TextActionRow& row : Editor::kTextActionTable)
    {
        INFO(row.desc.id);
        doc->RunTextAction(row.action);
    }
}

TEST_CASE("Text actions: a read-only document refuses the editing rows but still moves", "[text-actions]")
{
    Test::TempDir dir("te4_actions_ro");
    auto doc = OpenText(dir.path / "a.txt", std::string("ab\0cd\n", 6));   // a NUL byte: binary, read-only
    REQUIRE(doc->ReadOnly());
    const std::string before = TextOf(*doc);
    doc->RunTextAction(TextAction::DuplicateLine);
    doc->RunTextAction(TextAction::DeleteLine);
    doc->RunTextAction(TextAction::JoinLines);
    doc->RunTextAction(TextAction::Indent);
    CHECK(TextOf(*doc) == before);
    doc->RunTextAction(TextAction::DocumentEnd);
    CHECK(doc->View().Selections().Primary().head == doc->Buffer().Text().Size());
}

TEST_CASE("Text actions: comments use the grammar's tokens", "[text-actions]")
{
    Test::TempDir dir("te4_actions_comment");
    std::filesystem::create_directories(dir.path / "engine");
    {
        std::ofstream out(dir.path / "engine" / "Test.arcsyntax");
        out << R"({"format":"arcsyntax","version":1,"name":"Test","scope":"source.t","files":[".tst"],
            "comment":{"line":"//"},"patterns":[{"match":"[0-9]+","scope":"constant.numeric.t"}]})";
    }
    Editor::TextSyntaxService svc(std::make_unique<Text::ManualHighlightExecutor>(), dir.path / "engine");
    Editor::TextDocumentServices services;
    services.syntax = &svc;
    auto doc = OpenText(dir.path / "a.tst", "one\ntwo\n", services);
    doc->View().Selections().SetSingle(0, 0);
    doc->RunTextAction(TextAction::ToggleLineComment);
    CHECK(TextOf(*doc) == "// one\ntwo\n");
    doc->RunTextAction(TextAction::ToggleLineComment);
    CHECK(TextOf(*doc) == "one\ntwo\n");
}

TEST_CASE("Text actions: past editor.text.maxCursors a command asks first, and a yes runs it", "[text-actions]")
{
    Test::SkipIfCompiledOut("editor.text.maxCursors");   // R3-11: a Dev limit, compiled out of Dist
    const Test::ScopedCodeRung limit("editor.text.maxCursors", CVarValue::UInt32(2));
    Test::TempDir dir("te4_actions_limit");
    auto doc = OpenText(dir.path / "a.txt", "a a a a\n");
    Text::SelectionSet& sels = doc->View().Selections();
    sels.SetSingle(0, 1);                                        // "a" selected
    doc->RunTextAction(TextAction::SelectAllMatches);
    REQUIRE(doc->PendingCursorQuestion().has_value());
    CHECK(*doc->PendingCursorQuestion() == 4);
    CHECK(sels.Size() == 1);                                     // nothing happened yet
    doc->AnswerCursorQuestion(false);
    CHECK_FALSE(doc->PendingCursorQuestion().has_value());
    CHECK(sels.Size() == 1);
    doc->RunTextAction(TextAction::SelectAllMatches);
    doc->AnswerCursorQuestion(true);
    CHECK(sels.Size() == 4);
}

TEST_CASE("Text actions: the view's context (no rerun) carries the grammar and reports a refused cursor count as a note", "[text-actions]")
{
    Test::SkipIfCompiledOut("editor.text.maxCursors");   // R3-11: a Dev limit, compiled out of Dist
    const Test::ScopedCodeRung limit("editor.text.maxCursors", CVarValue::UInt32(2));
    Test::TempDir dir("te4_actions_context");
    auto doc = OpenText(dir.path / "a.txt", "x\n\tone\n");
    Text::EditContext ec = doc->MakeEditContext(doc->Model());   // what SetEditContextProvider hands the view
    CHECK(ec.display == &doc->Model().display);
    REQUIRE(ec.confirmCursors);
    CHECK_FALSE(ec.confirmCursors(5));                           // refused ...
    CHECK_FALSE(doc->PendingCursorQuestion().has_value());       // ... without a question (nothing to re-run)
    CHECK(doc->Note().find("editor.text.maxCursors") != std::string::npos);   // ... and said why
    // The view carries the document's provider: refusing hook included.
    const std::function<Text::EditContext(Editor::TextModel&)>& provider = doc->View().EditContextProvider();
    REQUIRE(provider);
    Text::EditContext viaView = provider(doc->Model());
    REQUIRE(viaView.confirmCursors);
    doc->ShowNote("");
    CHECK_FALSE(viaView.confirmCursors(5));
    CHECK_FALSE(doc->PendingCursorQuestion().has_value());
    CHECK(doc->Note().find("editor.text.maxCursors") != std::string::npos);
}
