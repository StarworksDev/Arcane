// Text editor TE2-13 (spec s5.1, s5.5): the view on a bare ImGui context --
// geometry, keyboard ownership, typing, baseline keys, read-only, click to
// place the caret, IME position, Ctrl+wheel zoom, the TE3 colour-run seam.
#include <catch2/catch_test_macros.hpp>

#include "TextEditor/TextSettings.hpp"
#include "TextEditor/View/TextEditorView.hpp"
#include "TextEditor/View/TextInputHook.hpp"

#include <Arcane/Config/Settings.hpp>

#include <imgui.h>
#include <imgui_internal.h>

#include <algorithm>
#include <functional>
#include <set>
#include <string>

using namespace Arcane::Editor;
using Arcane::Text::Rope;

namespace
{
    struct ImGuiHarness
    {
        ImGuiContext* prev = ImGui::GetCurrentContext();
        ImGuiContext* ctx = ImGui::CreateContext();
        ImGuiHarness()
        {
            ImGui::SetCurrentContext(ctx);
            ImGuiIO& io = ImGui::GetIO();
            io.DisplaySize = ImVec2(1024, 768);
            io.IniFilename = nullptr;
            unsigned char* px = nullptr;
            int w = 0, h = 0;
            io.Fonts->GetTexDataAsRGBA32(&px, &w, &h);
        }
        ~ImGuiHarness()
        {
            ImGui::DestroyContext(ctx);
            ImGui::SetCurrentContext(prev);
        }
        void Frame(const std::function<void()>& body)
        {
            ImGui::GetIO().DeltaTime = 1.0f / 60.0f;
            ImGui::NewFrame();
            ImGui::SetNextWindowPos(ImVec2(0, 0));
            ImGui::SetNextWindowSize(ImVec2(600, 400));
            ImGui::Begin("doc", nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoSavedSettings);
            body();
            ImGui::End();
            ImGui::Render();
        }
    };

    std::string Text(const TextModel& m) { return m.buffer.Text().ToString(); }
}

TEST_CASE("text view: geometry, keyboard ownership and the IME position at the primary caret", "[text-view]")
{
    ImGuiHarness h;
    TextModel model(Rope::FromUtf8("first line\nsecond\nthird\n"));
    TextEditorView view(model);
    view.Focus();
    ImGuiPlatformImeData ime;
    for (int i = 0; i < 2; ++i)
        h.Frame([&] { view.Draw("##tv", ImVec2(0, 0), false); ime = ImGui::GetCurrentContext()->PlatformImeData; });
    const TextViewFacts& f = view.Facts();
    CHECK(f.keyboardActive);
    CHECK(view.KeyboardActive());
    CHECK(f.lineHeight > 0.0f);
    CHECK(f.gutterWidth > 0.0f);
    CHECK(f.visibleRows == 4u);                            // three lines and the empty last one
    CHECK(f.firstVisibleRow == 0u);
    CHECK(ime.WantTextInput);
    CHECK(ime.WantVisible);
    CHECK(ime.InputLineHeight == f.lineHeight);
    CHECK(ime.InputPos.y == f.caretScreen.y);
    CHECK(ImGui::GetIO().WantCaptureKeyboard);
}

TEST_CASE("text view: typed characters insert, baseline keys move and edit, read-only blocks edits only", "[text-view]")
{
    ImGuiHarness h;
    TextModel model(Rope::FromUtf8("abc\ndef"));
    TextEditorView view(model);
    view.Focus();
    const auto draw = [&](bool ro) { h.Frame([&] { view.Draw("##tv", ImVec2(0, 0), ro); }); };
    const auto key = [&](ImGuiKey k, bool ro = false) { ImGui::GetIO().AddKeyEvent(k, true); draw(ro); ImGui::GetIO().AddKeyEvent(k, false); draw(ro); };
    draw(false);

    ImGui::GetIO().AddInputCharacter('X');
    draw(false);
    CHECK(Text(model) == "Xabc\ndef");

    key(ImGuiKey_RightArrow);
    key(ImGuiKey_Backspace);
    CHECK(Text(model) == "Xbc\ndef");
    key(ImGuiKey_Enter);
    CHECK(Text(model) == "X\nbc\ndef");
    key(ImGuiKey_End);
    ImGui::GetIO().AddKeyEvent(ImGuiMod_Shift, true);
    key(ImGuiKey_LeftArrow);
    ImGui::GetIO().AddKeyEvent(ImGuiMod_Shift, false);
    draw(false);
    const auto& sel = model.selections.Primary();
    CHECK((sel.anchor > sel.head ? sel.anchor - sel.head : sel.head - sel.anchor) == 1u);   // Shift+Left selected one character

    const std::string before = Text(model);
    ImGui::GetIO().AddInputCharacter('Q');
    draw(true);
    key(ImGuiKey_Delete, true);
    CHECK(Text(model) == before);                          // read-only: nothing typed or deleted...
    key(ImGuiKey_Home, true);
    CHECK(model.selections.Primary().head == model.buffer.Text().LineStart(1));   // ...but the caret still moves

    key(ImGuiKey_Tab);
    const auto& s = Arcane::Settings<TextSettings>();
    CHECK(Text(model).substr(2, s.insertSpaces ? static_cast<std::size_t>(s.tabSize) : 1u)
          == (s.insertSpaces ? std::string(static_cast<std::size_t>(s.tabSize), ' ') : std::string("\t")));
}

TEST_CASE("text view: keys and characters typed in one frame apply in arrival order (D-R1)", "[text-view]")
{
    ImGuiHarness h;
    TextModel model(Rope::FromUtf8("abc"));
    TextEditorView view(model);
    view.Focus();
    const auto draw = [&] { h.Frame([&] { view.Draw("##tv", ImVec2(0, 0), false); }); };
    draw();
    draw();
    ImGuiIO& io = ImGui::GetIO();
    io.AddInputCharacter('X');
    io.AddKeyEvent(ImGuiKey_End, true);                    // ImGui trickles End and Y to the next frame; the stream reads them now
    io.AddInputCharacter('Y');
    draw();
    io.AddKeyEvent(ImGuiKey_End, false);
    draw();
    CHECK(Text(model) == "XabcY");                         // grouped by kind it would read "abcXY"

    // Rev-2 A12: a chord in the stream is not the plain view's -- nothing is typed for it.
    io.AddKeyEvent(ImGuiKey_Home, true);
    draw();
    io.AddKeyEvent(ImGuiKey_Home, false);
    io.AddInputCharacter('1');
    io.AddKeyEvent(ImGuiMod_Ctrl, true);
    io.AddKeyEvent(ImGuiKey_K, true);
    io.AddKeyEvent(ImGuiKey_K, false);
    io.AddKeyEvent(ImGuiMod_Ctrl, false);
    io.AddInputCharacter('2');
    draw();
    draw();
    CHECK(Text(model) == "12XabcY");
}

TEST_CASE("text view: commands take the EditContext from the installed provider", "[text-view]")
{
    ImGuiHarness h;
    TextModel model(Rope::FromUtf8("abc"));
    TextEditorView view(model);
    int calls = 0;
    view.SetEditContextProvider([&](TextModel& m)
    {
        ++calls;
        Arcane::Text::EditContext ctx = DefaultEditContext(m);
        ctx.tabSize = 2;
        ctx.insertSpaces = true;
        return ctx;
    });
    view.Focus();
    const auto draw = [&] { h.Frame([&] { view.Draw("##tv", ImVec2(0, 0), false); }); };
    draw();
    ImGui::GetIO().AddKeyEvent(ImGuiKey_Tab, true);
    draw();
    ImGui::GetIO().AddKeyEvent(ImGuiKey_Tab, false);
    draw();
    CHECK(Text(model) == "  abc");                         // the provider's two-column tab stop
    CHECK(calls > 0);
}

TEST_CASE("text view: a click places the caret where the glyphs are", "[text-view]")
{
    ImGuiHarness h;
    TextModel model(Rope::FromUtf8("alpha\nbravo charlie\n"));
    TextEditorView view(model);
    float advance = 0.0f;
    h.Frame([&]
    {
        view.Draw("##tv", ImVec2(0, 0), false);
        ImGui::PushFont(nullptr, Arcane::Settings<TextSettings>().fontSize);
        advance = ImGui::GetFontBaked()->GetCharAdvance('x');   // the default font is monospaced
        ImGui::PopFont();
    });
    const TextViewFacts f = view.Facts();
    ImGuiIO& io = ImGui::GetIO();
    io.AddMousePosEvent(f.textOrigin.x + advance * 3.2f, f.textOrigin.y + f.lineHeight * 1.5f);
    h.Frame([&] { view.Draw("##tv", ImVec2(0, 0), false); });
    io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
    h.Frame([&] { view.Draw("##tv", ImVec2(0, 0), false); });
    io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
    h.Frame([&] { view.Draw("##tv", ImVec2(0, 0), false); });
    CHECK(model.selections.Size() == 1u);
    CHECK(model.selections.Primary().head == model.buffer.Text().LineStart(1) + 3u);
    CHECK(view.KeyboardActive());                          // a click takes the keyboard
}

TEST_CASE("text view: Ctrl+wheel zooms this view; the colour-run seam is asked for visible rows only", "[text-view]")
{
    ImGuiHarness h;
    std::string many;
    for (int i = 0; i < 500; ++i) many += "row " + std::to_string(i) + "\n";
    TextModel model(Rope::FromUtf8(many));
    TextEditorView view(model);
    std::set<std::uint32_t> asked;
    view.SetRowColorRuns([&](std::uint32_t row, std::vector<ViewColorRun>& out)
    {
        asked.insert(row);
        out.push_back({ 0, IM_COL32(255, 0, 0, 255) });
        return true;
    });
    h.Frame([&] { view.Draw("##tv", ImVec2(0, 0), false); });
    REQUIRE_FALSE(asked.empty());
    CHECK(*asked.begin() == 0u);
    CHECK(asked.size() == view.Facts().visibleRows);       // never the 500 rows of the file
    CHECK(asked.size() < 100u);

    ImGuiIO& io = ImGui::GetIO();
    const TextViewFacts f = view.Facts();
    io.AddMousePosEvent(f.textOrigin.x + 20.0f, f.textOrigin.y + 20.0f);
    io.AddKeyEvent(ImGuiMod_Ctrl, true);
    h.Frame([&] { view.Draw("##tv", ImVec2(0, 0), false); });
    io.AddMouseWheelEvent(0.0f, 1.0f);
    h.Frame([&] { view.Draw("##tv", ImVec2(0, 0), false); });
    io.AddKeyEvent(ImGuiMod_Ctrl, false);
    h.Frame([&] { view.Draw("##tv", ImVec2(0, 0), false); });
    CHECK(view.Zoom() > 1.0f);
    view.SetZoom(100.0f);
    CHECK(view.Zoom() == 4.0f);                            // clamped
}

TEST_CASE("text view: invalid bytes and tabs draw without asserting", "[text-view]")
{
    ImGuiHarness h;
    TextModel model(Rope::FromUtf8("a\xE9" "b\tc\x01\n\xFF\xFE"));
    TextEditorView view(model);
    view.Focus();
    int vertices = 0;
    h.Frame([&] { view.Draw("##tv", ImVec2(0, 0), true); });
    h.Frame([&] { view.Draw("##tv", ImVec2(0, 0), true); });
    vertices = ImGui::GetDrawData()->TotalVtxCount;
    CHECK(vertices > 0);
}

TEST_CASE("text view: a Newline then MoveDown in one frame lands on the row the Newline made (a fresh context per command)", "[text-view]")
{
    // Carried review item: every TextCommands dispatch takes a fresh
    // DefaultEditContext (which resyncs the DisplayMap). One context kept across
    // the Newline would still map two rows, and MoveDown would run to the end.
    ImGuiHarness h;
    TextModel model(Rope::FromUtf8("abc\nxyz"));
    TextEditorView view(model);
    view.Focus();
    const auto draw = [&] { h.Frame([&] { view.Draw("##tv", ImVec2(0, 0), false); }); };
    draw();
    draw();
    ImGuiIO& io = ImGui::GetIO();
    io.AddKeyEvent(ImGuiKey_Enter, true);
    io.AddKeyEvent(ImGuiKey_Enter, false);
    io.AddKeyEvent(ImGuiKey_DownArrow, true);
    io.AddKeyEvent(ImGuiKey_DownArrow, false);
    draw();
    draw();
    REQUIRE(Text(model) == "\nabc\nxyz");
    CHECK(model.selections.Primary().head == model.buffer.Text().LineStart(2));
}

TEST_CASE("text view: losing the keyboard turns the hook's command mode off and gives the IME back", "[text-view]")
{
    // Carried review item: the process-wide hook swallows WM_DEADCHAR in command
    // mode and takes the IME from the one SDL window; a view that keeps them past
    // its focus breaks dead keys and the IME in every other ImGui text field.
    struct RestoreHook
    {
        ~RestoreHook()
        {
            TextInputHook::Get().SetCommandMode(false);
            TextInputHook::Get().SetImeAllowed(true);
        }
    } restore;
    ImGuiHarness h;
    TextModel model(Rope::FromUtf8("abc"));
    TextEditorView view(model);
    view.Focus();
    TextInputHook& hook = TextInputHook::Get();
    const auto draw = [&] { h.Frame([&] { view.Draw("##tv", ImVec2(0, 0), false); }); };
    draw();
    REQUIRE(view.KeyboardActive());
    hook.SetCommandMode(true);    // what TE5's vim Normal mode sets
    hook.SetImeAllowed(false);
    draw();
    CHECK(view.KeyboardActive());
    CHECK(hook.CommandMode());    // left alone while the view owns the keyboard
    CHECK_FALSE(hook.ImeAllowed());

    h.Frame([&]
    {
        view.Draw("##tv", ImVec2(0, 0), false);
        ImGui::ClearActiveID();   // the keyboard goes elsewhere
        ImGui::FocusWindow(nullptr);
    });
    draw();
    CHECK_FALSE(view.KeyboardActive());
    CHECK_FALSE(hook.CommandMode());
    CHECK(hook.ImeAllowed());
}

TEST_CASE("text view: the frame that removes a line draws from the edited rows (fix round 1)", "[text-view]")
{
    ImGuiHarness h;
    TextModel model(Rope::FromUtf8("a\nb"));
    TextEditorView view(model);
    view.Focus();
    const auto draw = [&] { h.Frame([&] { view.Draw("##tv", ImVec2(0, 0), false); }); };
    ImGuiIO& io = ImGui::GetIO();
    draw();
    io.AddKeyEvent(ImGuiKey_DownArrow, true);
    draw();
    io.AddKeyEvent(ImGuiKey_DownArrow, false);
    draw();
    REQUIRE(model.selections.Primary().head == model.buffer.Text().LineStart(1));
    REQUIRE(view.Facts().visibleRows == 2u);

    io.AddKeyEvent(ImGuiKey_Backspace, true);
    draw();                                                // the edit and the draw in ONE frame
    CHECK(Text(model) == "ab");
    CHECK(view.Facts().visibleRows == 1u);                 // not the pre-edit two rows
    io.AddKeyEvent(ImGuiKey_Backspace, false);
    draw();
}

TEST_CASE("text view: deleting a multi-line selection with the end of the file in view stays in range (fix round 1)", "[text-view]")
{
    ImGuiHarness h;
    std::string ten;
    for (int i = 0; i < 10; ++i) ten += "line " + std::to_string(i) + "\n";
    TextModel model(Rope::FromUtf8(ten));
    TextEditorView view(model);
    std::uint32_t maxAsked = 0;
    view.SetRowColorRuns([&](std::uint32_t row, std::vector<ViewColorRun>&)
    {
        maxAsked = std::max(maxAsked, row);
        return false;
    });
    view.Focus();
    const auto draw = [&] { h.Frame([&] { view.Draw("##tv", ImVec2(0, 0), false); }); };
    draw();
    // Select from the start of row 2 to the end of the file (as Shift+Ctrl+End would), outside the measured frame.
    {
        Arcane::Text::TextCommands cmds(model.buffer, model.selections, DefaultEditContext(model));
        const auto start = model.buffer.Text().LineStart(2);
        cmds.SetSelections({ Arcane::Text::Selection{ 0, model.buffer.Text().Size(), start, std::nullopt } });
    }
    draw();
    REQUIRE(view.Facts().visibleRows == 11u);              // the whole file and its empty last row are in view

    ImGuiIO& io = ImGui::GetIO();
    io.AddKeyEvent(ImGuiKey_Delete, true);
    maxAsked = 0;
    draw();                                                // the delete and the draw in ONE frame
    CHECK(Text(model) == "line 0\nline 1\n");
    CHECK(view.Facts().visibleRows == model.buffer.Text().LineCount());
    CHECK(maxAsked < model.buffer.Text().LineCount());     // no row past the new end was asked for
    io.AddKeyEvent(ImGuiKey_Delete, false);
    draw();
}

TEST_CASE("text view: the effective font size stays inside editor.text.fontSize's Range at any zoom (fix round 1)", "[text-view]")
{
    (void)Arcane::Settings<TextSettings>();               // the cvar (and its reflected Range) is registered
    CHECK(EffectiveTextFontSize(60.0f, 4.0f) <= 72.0f);    // a large size at the maximum zoom
    CHECK(EffectiveTextFontSize(60.0f, 100.0f) == 72.0f);
    CHECK(EffectiveTextFontSize(6.0f, 0.5f) == 6.0f);      // and never below the minimum
    CHECK(EffectiveTextFontSize(16.0f, 1.0f) == 16.0f);
}

TEST_CASE("text view: a mouse-down outside the view releases the keyboard, command mode and the IME (TE2-18 carry)", "[text-view]")
{
    // Review carry: a click on EMPTY space in another window sets no ActiveId, and ImGui
    // does not refocus while one is held, so the view kept the keyboard (and
    // OwnsSharedVerbs). The view itself lets go when a button goes down outside its rect.
    struct RestoreHook
    {
        ~RestoreHook()
        {
            TextInputHook::Get().SetCommandMode(false);
            TextInputHook::Get().SetImeAllowed(true);
        }
    } restore;
    ImGuiHarness h;
    TextModel model(Rope::FromUtf8("abc"));
    TextEditorView view(model);
    view.Focus();
    TextInputHook& hook = TextInputHook::Get();
    const auto draw = [&] { h.Frame([&] { view.Draw("##tv", ImVec2(0, 0), false); }); };
    draw();
    REQUIRE(view.KeyboardActive());
    hook.SetCommandMode(true);
    hook.SetImeAllowed(false);
    draw();
    REQUIRE(view.KeyboardActive());

    ImGuiIO& io = ImGui::GetIO();
    io.AddMousePosEvent(900.0f, 700.0f);   // the harness window is 600x400: this is empty space
    draw();
    CHECK(view.KeyboardActive());          // hovering alone changes nothing
    io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
    draw();
    CHECK_FALSE(view.KeyboardActive());
    CHECK_FALSE(hook.CommandMode());
    CHECK(hook.ImeAllowed());
    io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
    draw();
    CHECK(model.selections.Primary().head == 0u);   // the press did not move the caret
}

TEST_CASE("text view: a button drawn above an active view takes its click in one press-release (TE2-20 fix 1, I2)", "[text-view]")
{
    // While the view holds ActiveId, ImGui::ItemHoverable refuses every other item unless
    // ActiveIdAllowOverlap is set: the banner's Save As button lost its press.
    ImGuiHarness h;
    TextModel model(Rope::FromUtf8("abc"));
    TextEditorView view(model);
    view.Focus();
    int clicks = 0;
    const auto draw = [&]
    {
        h.Frame([&]
        {
            if (ImGui::SmallButton("Save As..."))
                ++clicks;
            view.Draw("##tv", ImVec2(0, 0), false);
        });
    };
    draw();
    draw();
    REQUIRE(view.KeyboardActive());
    ImGuiIO& io = ImGui::GetIO();
    io.AddMousePosEvent(20.0f, 14.0f);
    draw();
    io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
    draw();
    io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
    draw();
    CHECK(clicks == 1);
}

TEST_CASE("text view: a drag that starts inside the view and leaves its rect keeps the keyboard (TE2-20 fix 1, M10)", "[text-view]")
{
    ImGuiHarness h;
    TextModel model(Rope::FromUtf8("alpha\nbravo charlie\n"));
    TextEditorView view(model);
    const auto draw = [&] { h.Frame([&] { view.Draw("##tv", ImVec2(0, 0), false); }); };
    draw();
    const TextViewFacts f = view.Facts();
    ImGuiIO& io = ImGui::GetIO();
    io.AddMousePosEvent(f.textOrigin.x + 20.0f, f.textOrigin.y + f.lineHeight * 0.5f);
    draw();
    io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
    draw();
    REQUIRE(view.KeyboardActive());
    io.AddMousePosEvent(900.0f, 700.0f);   // drag out of the view and the window
    draw();
    draw();
    CHECK(view.KeyboardActive());
    io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
    draw();
}

TEST_CASE("text view: a reveal asked before the view has a size waits for the first sized Draw (TE2-21 fix 1, M2)", "[text-view]")
{
    // A view opened by a scripted --open-path is first drawn in a window with no
    // laid-out text area. Revealing against that width would scroll the caret's
    // column off the left edge (the first bless of editor-text-doc). The request
    // must survive the unsized frame and land on the first sized one.
    ImGuiHarness h;
    std::string text;
    for (int i = 0; i < 100; ++i)
        text += std::string(120, 'a') + "\n";   // wider than the 600 px window: a real horizontal scroll range
    TextModel model(Rope::FromUtf8(text));
    TextEditorView view(model);
    const Arcane::Text::ByteOffset row80 = model.buffer.Text().LineStart(80);
    view.RevealOffset(row80, false);

    h.Frame([&] { view.Draw("##tv", ImVec2(1.0f, 1.0f), false); });   // unsized: no text area yet
    CHECK(view.Facts().firstVisibleRow == 0u);
    for (int i = 0; i < 2; ++i)                                        // sized: the reveal applies (scroll lands next frame)
        h.Frame([&] { view.Draw("##tv", ImVec2(0, 0), false); });
    const TextViewFacts& f = view.Facts();
    CHECK(f.firstVisibleRow <= 80u);
    CHECK(80u < f.firstVisibleRow + f.visibleRows);                   // row 80 on screen: the request was kept
    CHECK(f.firstVisibleRow > 0u);
    CHECK(f.textOrigin.x == f.clipMin.x + f.gutterWidth);             // column 0 stays at the left edge: no horizontal scroll
}
