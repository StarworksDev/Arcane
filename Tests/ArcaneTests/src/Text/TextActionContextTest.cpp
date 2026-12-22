// TE4-1 (spec s7.2): ActionContext::TextDocument -- named, ranked with the
// panels, overlapping Global and Document; its rows stay live while the text
// view takes text input; a bare "[" is a labelled key so Ctrl+[ parses.
#include <catch2/catch_test_macros.hpp>
#include "Input/EditorActions.hpp"
#include <Arcane/Config/CVarRegistry.hpp>
#include <Arcane/Input/InputSnapshot.hpp>
#include <Arcane/Input/KeyLayout.hpp>
#include <imgui.h>
#include <string_view>

using namespace Arcane::Editor;

TEST_CASE("TextDocument context: name, specificity, overlap", "[text-actions]")
{
    CHECK(std::string_view(ActionContextName(ActionContext::TextDocument)) == "Text document");
    CHECK(ContextSpecificity(ActionContext::TextDocument) == 2);
    CHECK(ContextSpecificity(ActionContext::TextDocument) > ContextSpecificity(ActionContext::Document));
    CHECK(ContextSpecificity(ActionContext::TextDocument) < ContextSpecificity(ActionContext::Text));
    CHECK(ContextsOverlap(ActionContext::TextDocument, ActionContext::Global));
    CHECK(ContextsOverlap(ActionContext::Global, ActionContext::TextDocument));
    CHECK(ContextsOverlap(ActionContext::TextDocument, ActionContext::Document));
    CHECK(ContextsOverlap(ActionContext::Document, ActionContext::TextDocument));
    CHECK(ContextsOverlap(ActionContext::TextDocument, ActionContext::TextDocument));
    CHECK_FALSE(ContextsOverlap(ActionContext::TextDocument, ActionContext::Text));       // a field's Enter/Escape never meets a text row
    CHECK_FALSE(ContextsOverlap(ActionContext::TextDocument, ActionContext::Outliner));   // F2 rename vs F2 next bookmark
    CHECK_FALSE(ContextsOverlap(ActionContext::TextDocument, ActionContext::Graph));
    CHECK_FALSE(ContextsOverlap(ActionContext::TextDocument, ActionContext::AssetBrowser));
    CHECK(UsesImGuiRoute(ActionContext::TextDocument));
}

TEST_CASE("Key chords: a bare [ is a labelled key; Ctrl+[ and Ctrl+Shift+[ parse and round-trip", "[text-actions]")
{
    const auto outdent = ParseKeyChord("Ctrl+[");
    REQUIRE(outdent.has_value());
    CHECK(outdent->ctrl);
    CHECK(outdent->type == KeyType::Labelled);
    CHECK(outdent->key == '[');
    CHECK(FormatKeyChord(*outdent) == "Ctrl+[");
    const auto fold = ParseKeyChord("Ctrl+Shift+[");
    REQUIRE(fold.has_value());
    CHECK(fold->shift);
    CHECK(fold->key == '[');
    CHECK(FormatKeyChord(*fold) == "Ctrl+Shift+[");
    REQUIRE(ParseKeyChord("[").has_value());
    CHECK(ParseKeyChord("[")->key == '[');
    CHECK(ParseKeyChord("[KeyW]")->type == KeyType::Physical);   // a physical name is still one
    CHECK_FALSE(ParseKeyChord("[KeyQQ]").has_value());
    CHECK(FormatKeyChord(*ParseKeyChord("Ctrl+]")) == "Ctrl+]");
    // The Shortcuts page's capture of Ctrl + the BracketLeft scancode (47) formats to text that parses back.
    const KeyChord physical{ true, false, false, false, KeyType::Physical, 47 };
    const KeyChord labelled = ToKeyType(physical, KeyType::Labelled);
    const auto reparsed = ParseKeyChord(FormatKeyChord(labelled));
    REQUIRE(reparsed.has_value());
    CHECK(*reparsed == labelled);
}

TEST_CASE("TextDocument rows fire while the text view takes text input; a panel row does not", "[text-actions]")
{
    Arcane::CVarRegistry reg;
    EditorActions actions(reg);
    actions.Register({ "t.lineStart", "Line Start", ActionContext::TextDocument, "Home" });
    actions.Register({ "t.next", "Next Asset", ActionContext::AssetBrowser, "Down" });
    ImGuiContext* prev = ImGui::GetCurrentContext();
    ImGuiContext* ctx = ImGui::CreateContext();
    ImGui::SetCurrentContext(ctx);
    ImGuiIO& io = ImGui::GetIO();
    io.DisplaySize = ImVec2(800, 600);
    io.IniFilename = nullptr;
    unsigned char* px = nullptr; int w = 0, h = 0;
    io.Fonts->GetTexDataAsRGBA32(&px, &w, &h);
    bool home = false, down = false;
    const auto frame = [&](bool typing, bool capture)
    {
        Arcane::InputSnapshot s;
        ActionFrameInput in; in.snap = &s; in.captureLive = capture; in.dt = 1.0 / 60.0;
        actions.BeginFrame(in);
        io.DeltaTime = 1.0f / 60.0f;
        ImGui::NewFrame();
        io.WantTextInput = typing;   // what the text view's PlatformImeData.WantTextInput makes it
        home = actions.Pressed("t.lineStart");
        down = actions.Pressed("t.next");
        ImGui::Render();
    };
    frame(true, false);
    io.AddKeyEvent(ImGuiKey_Home, true);
    io.AddKeyEvent(ImGuiKey_DownArrow, true);
    frame(true, false);
    CHECK(home);          // the text document is the typist: Home is navigation, never text
    CHECK_FALSE(down);    // an Asset Browser row keeps the typing gate
    io.AddKeyEvent(ImGuiKey_Home, false);
    io.AddKeyEvent(ImGuiKey_DownArrow, false);
    frame(false, false);
    io.AddKeyEvent(ImGuiKey_DownArrow, true);
    frame(false, false);
    CHECK(down);
    io.AddKeyEvent(ImGuiKey_DownArrow, false);
    frame(false, true);
    io.AddKeyEvent(ImGuiKey_Home, true);
    frame(true, true);
    CHECK_FALSE(home);    // an Input Actions rebind capture owns the keyboard
    ImGui::DestroyContext(ctx);
    ImGui::SetCurrentContext(prev);
}
