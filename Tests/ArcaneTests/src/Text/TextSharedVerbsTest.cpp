// Text editor TE2-18 (spec s5.5, s7): the shared verbs reach a text document
// through the editor's own action ids; Ctrl+F4 closes; each document owns its
// history; multi-cursor copy stores one entry per cursor and a paste with the
// same cursor count distributes them.
#include <catch2/catch_test_macros.hpp>

#include "Documents/DocumentHost.hpp"
#include "Input/EditorActionTable.hpp"
#include "Input/EditorActions.hpp"
#include <Arcane/Text/Core/TextCommands.hpp>
#include "TextEditor/Document/TextDocument.hpp"
#include "TextEditor/TextActions.hpp"
#include "TextEditor/View/TextClipboard.hpp"
#include "TextEditor/View/TextEditorView.hpp"
#include "TextEditor/View/TextInputHook.hpp"
#include "TextEditor/View/TextModel.hpp"
#include "Viewport/ViewportActions.hpp"

#include <Arcane/Config/CVarRegistry.hpp>
#include <Arcane/Input/InputSnapshot.hpp>
#include <Arcane/Input/KeyLayout.hpp>

#include <imgui.h>
#include <imgui_internal.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <string>

using namespace Arcane::Editor;
using Arcane::Text::Selection;

namespace
{
    struct ImGuiScope
    {
        ImGuiContext* prev = ImGui::GetCurrentContext();
        ImGuiContext* ctx = ImGui::CreateContext();
        ImGuiScope()
        {
            ImGui::SetCurrentContext(ctx);
            ImGuiIO& io = ImGui::GetIO();
            io.DisplaySize = ImVec2(800, 600);
            io.IniFilename = nullptr;
            unsigned char* px = nullptr;
            int w = 0, h = 0;
            io.Fonts->GetTexDataAsRGBA32(&px, &w, &h);
        }
        ~ImGuiScope()
        {
            ImGui::DestroyContext(ctx);
            ImGui::SetCurrentContext(prev);
        }
    };

    TextSharedVerbs PressAndRead(EditorActions& actions, ImGuiKeyChord mods, ImGuiKey key)
    {
        ImGuiIO& io = ImGui::GetIO();
        TextSharedVerbs got;
        const auto frame = [&] { io.DeltaTime = 1.0f / 60.0f; ImGui::NewFrame(); const TextSharedVerbs v = ReadTextSharedVerbs(actions);
                                 got.undo |= v.undo; got.redo |= v.redo; got.cut |= v.cut; got.copy |= v.copy; got.paste |= v.paste; got.close |= v.close;
                                 ImGui::Render(); };
        frame();
        if (mods & ImGuiMod_Ctrl) io.AddKeyEvent(ImGuiMod_Ctrl, true);
        if (mods & ImGuiMod_Shift) io.AddKeyEvent(ImGuiMod_Shift, true);
        io.AddKeyEvent(key, true);
        frame();
        frame();
        io.AddKeyEvent(key, false);
        if (mods & ImGuiMod_Ctrl) io.AddKeyEvent(ImGuiMod_Ctrl, false);
        if (mods & ImGuiMod_Shift) io.AddKeyEvent(ImGuiMod_Shift, false);
        frame();
        return got;
    }
}

TEST_CASE("text clipboard: line endings normalise; one entry per cursor distributes on an equal count", "[text-actions]")
{
    CHECK(NormalizeClipboardText("a\r\nb\rc\n") == "a\nb\nc\n");
    std::string os;
    const TextClipboard fake{ [&](const std::string& s) { os = s; }, [&] { return os; } };
    CopyToClipboard(fake, { "alpha", "beta" });
    CHECK(os == "alpha\nbeta");
    CHECK(PasteForCursors(os, 2) == std::vector<std::string>{ "alpha", "beta" });     // remembered parts
    CHECK(PasteForCursors(os, 3) == std::vector<std::string>(3, "alpha\nbeta"));      // a different count: the whole text each
    CHECK(PasteForCursors("x\ny\nz\n", 3) == std::vector<std::string>{ "x", "y", "z" }); // copied elsewhere: one line per cursor
    CHECK(PasteForCursors("solo", 1) == std::vector<std::string>{ "solo" });
}

TEST_CASE("text verbs: the editor's own action ids, rebinding included; Ctrl+F4 closes", "[text-actions]")
{
    const ImGuiScope scope;
    Arcane::CVarRegistry reg;
    EditorActions actions(reg);
    RegisterEditorActions(actions);
    CHECK(PressAndRead(actions, ImGuiMod_Ctrl, ImGuiKey_Z).undo);
    CHECK(PressAndRead(actions, ImGuiMod_Ctrl, ImGuiKey_Y).redo);
    CHECK(PressAndRead(actions, ImGuiMod_Ctrl | ImGuiMod_Shift, ImGuiKey_Z).redo);
    CHECK(PressAndRead(actions, ImGuiMod_Ctrl, ImGuiKey_X).cut);
    CHECK(PressAndRead(actions, ImGuiMod_Ctrl, ImGuiKey_C).copy);
    CHECK(PressAndRead(actions, ImGuiMod_Ctrl, ImGuiKey_V).paste);
    CHECK(PressAndRead(actions, ImGuiMod_Ctrl, ImGuiKey_W).close);
    CHECK(PressAndRead(actions, ImGuiMod_Ctrl, ImGuiKey_F4).close);
    reg.Set(actions.HandleOf("edit.undo"), Arcane::CVarValue::String("Ctrl+U"), Arcane::SetBy::EditorUser, "editor", Arcane::CVarContext::Editor);
    reg.Publish();
    actions.RefreshBindings();
    CHECK_FALSE(PressAndRead(actions, ImGuiMod_Ctrl, ImGuiKey_Z).undo);
    CHECK(PressAndRead(actions, ImGuiMod_Ctrl, ImGuiKey_U).undo);   // rebinding Undo rebinds it here too
}

TEST_CASE("text verbs: document.closeAlt is a Global Ctrl+F4 row the Global close route reads", "[text-actions]")
{
    const auto it = std::find_if(kEditorActionTable.begin(), kEditorActionTable.end(),
                                 [](const EditorActionDesc& d) { return d.id == "document.closeAlt"; });
    REQUIRE(it != kEditorActionTable.end());
    CHECK(it->context == ActionContext::Global);
    CHECK(it->defaultChord == "Ctrl+F4");

    Arcane::CVarRegistry reg;
    EditorActions actions(reg);
    RegisterEditorActions(actions);
    Arcane::InputSnapshot none, f4;
    f4.SetScancode(Arcane::Keys::kScanLCtrl);
    f4.SetScancode(Arcane::Keys::kScanF4);
    f4.AddKeycode(static_cast<std::uint32_t>(Arcane::Keys::FKey(4)));
    ActionFrameInput in;
    in.dt = 1.0 / 60.0;
    in.snap = &none;
    actions.BeginFrame(in);
    in.snap = &f4;
    actions.BeginFrame(in);
    CHECK(ReadGlobalShortcuts(actions).closeDocument);
}

TEST_CASE("text verbs: per-document history, multi-cursor cut/copy/paste, read-only, close", "[text-actions]")
{
    const std::filesystem::path p = std::filesystem::temp_directory_path() / "arcane-te2-verbs.txt";
    std::ofstream(p, std::ios::binary) << "aa bb\n";
    std::string os;
    TextDocumentServices services;
    services.clipboard = TextClipboard{ [&](const std::string& s) { os = s; }, [&] { return os; } };
    std::string error;
    auto doc = TextDocument::Open(p, services, error);
    REQUIRE(doc != nullptr);
    TextModel& model = doc->Model();
    const auto selectTwo = [&]
    {
        Arcane::Text::TextCommands(model.buffer, model.selections, DefaultEditContext(model))
            .SetSelections({ Selection{ 0, 0, 2, std::nullopt }, Selection{ 0, 3, 5, std::nullopt } });
    };
    selectTwo();
    bool close = false;

    doc->ApplySharedVerbs(TextSharedVerbs{ .copy = true }, close);
    CHECK(os == "aa\nbb");
    doc->ApplySharedVerbs(TextSharedVerbs{ .cut = true }, close);
    CHECK(doc->Model().buffer.Text().ToString() == " \n");
    CHECK(doc->Model().selections.Size() == 2u);
    doc->ApplySharedVerbs(TextSharedVerbs{ .paste = true }, close);       // two cursors, two parts: each gets its own
    CHECK(doc->Model().buffer.Text().ToString() == "aa bb\n");
    doc->ApplySharedVerbs(TextSharedVerbs{ .undo = true }, close);
    CHECK(doc->Model().buffer.Text().ToString() == " \n");
    doc->ApplySharedVerbs(TextSharedVerbs{ .redo = true }, close);
    CHECK(doc->Model().buffer.Text().ToString() == "aa bb\n");
    CHECK_FALSE(close);

    selectTwo();
    doc->SetReadOnlyLock(true);
    os = "zz";
    doc->ApplySharedVerbs(TextSharedVerbs{ .cut = true, .paste = true }, close);
    CHECK(doc->Model().buffer.Text().ToString() == "aa bb\n");          // read-only: nothing changes...
    CHECK(os == "aa\nbb");                                               // ...but copying (cut's copy half) still works
    doc->ApplySharedVerbs(TextSharedVerbs{ .close = true }, close);
    CHECK(close);
    CHECK_FALSE(doc->OwnsSharedVerbs());                                 // its view is not drawn, so it owns no keys
    std::filesystem::remove(p);
}

TEST_CASE("text verbs: DocumentHost reports a focused document that owns the shared verbs", "[text-actions]")
{
    struct OwningDoc final : EditorDocument
    {
        std::string title = "t";
        bool focused = true, owns = true;
        const std::string& Title() const override { return title; }
        Arcane::Guid AssetGuid() const override { return Arcane::Guid::Nil(); }
        bool Dirty() const override { return false; }
        bool Save() override { return true; }
        bool WindowFocused() const override { return focused; }
        bool OwnsSharedVerbs() const override { return owns; }
        void Draw(bool&) override {}
        void NoteMoved(const std::filesystem::path&) override {}
    };
    DocumentHost host;
    auto* d = static_cast<OwningDoc*>(host.Add(std::make_unique<OwningDoc>()));
    CHECK(host.DocumentOwnsSharedVerbs());
    d->owns = false;
    CHECK_FALSE(host.DocumentOwnsSharedVerbs());
    d->owns = true;
    d->focused = false;
    CHECK_FALSE(host.DocumentOwnsSharedVerbs());
}

namespace
{
    struct HookRestore
    {
        ~HookRestore()
        {
            TextInputHook::Get().SetCommandMode(false);
            TextInputHook::Get().SetImeAllowed(true);
        }
    };
}

TEST_CASE("text verbs: a text document that is not drawn this frame releases command mode and the IME (ledger carry a)", "[text-actions]")
{
    const HookRestore restore;
    const ImGuiScope scope;
    const std::filesystem::path p = std::filesystem::temp_directory_path() / "arcane-te2-hidden.txt";
    std::ofstream(p, std::ios::binary) << "abc\n";
    TextDocumentServices services;
    std::string error;
    auto doc = TextDocument::Open(p, services, error);
    REQUIRE(doc != nullptr);
    doc->View().Focus();

    ImGuiIO& io = ImGui::GetIO();
    const auto frame = [&](bool collapsed)
    {
        io.DeltaTime = 1.0f / 60.0f;
        ImGui::NewFrame();
        if (collapsed)
            ImGui::SetNextWindowCollapsed(true, ImGuiCond_Always);   // Begin returns false: what a hidden dock tab does
        bool close = false;
        doc->Draw(close);
        ImGui::Render();
    };
    frame(false);
    frame(false);
    REQUIRE(doc->OwnsSharedVerbs());
    TextInputHook::Get().SetCommandMode(true);    // what TE5's vim Normal mode sets
    TextInputHook::Get().SetImeAllowed(false);
    frame(false);
    CHECK(TextInputHook::Get().CommandMode());     // still owned while drawn and focused

    frame(true);                                   // the tab is hidden: not drawn this frame
    CHECK_FALSE(doc->OwnsSharedVerbs());
    CHECK_FALSE(TextInputHook::Get().CommandMode());
    CHECK(TextInputHook::Get().ImeAllowed());
    std::filesystem::remove(p);
}

TEST_CASE("text verbs: Ctrl+wheel over the view zooms it and never scrolls the host window (ledger carry b)", "[text-actions]")
{
    const ImGuiScope scope;
    TextModel model(Arcane::Text::Rope::FromUtf8("abc\n"));
    TextEditorView view(model);
    ImGuiIO& io = ImGui::GetIO();
    const auto frame = [&]
    {
        io.DeltaTime = 1.0f / 60.0f;
        ImGui::NewFrame();
        ImGui::SetNextWindowPos(ImVec2(0, 0));
        ImGui::SetNextWindowSize(ImVec2(600, 400));
        ImGui::Begin("host", nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoSavedSettings);
        ImGui::Dummy(ImVec2(10.0f, 40.0f));                 // the host scrolls: its content is taller than the window
        view.Draw("##tv", ImVec2(0.0f, 600.0f), false);
        ImGui::Dummy(ImVec2(10.0f, 2000.0f));
        ImGui::End();
        ImGui::Render();
    };
    frame();
    io.AddMousePosEvent(200.0f, 120.0f);
    frame();
    ImGuiWindow* host = ImGui::FindWindowByName("host");
    REQUIRE(host != nullptr);
    REQUIRE(host->ScrollMax.y > 0.0f);
    const float before = host->Scroll.y;
    io.AddKeyEvent(ImGuiMod_Ctrl, true);
    frame();
    io.AddMouseWheelEvent(0.0f, -1.0f);
    frame();
    frame();
    io.AddKeyEvent(ImGuiMod_Ctrl, false);
    frame();
    CHECK(host->Scroll.y == before);
    CHECK(view.Zoom() < 1.0f);
}
