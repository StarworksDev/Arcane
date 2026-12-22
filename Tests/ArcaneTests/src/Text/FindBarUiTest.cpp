// TE4-11 (spec s5.2): the find bar draws above the document and answers its
// keys: typing searches, Enter / Shift+Enter move, Alt+Enter makes cursors,
// Escape closes.
#include <catch2/catch_test_macros.hpp>
#include "TextEditor/View/FindBar.hpp"
#include <imgui.h>
#include <chrono>
#include <string>

using namespace Arcane;
using namespace Arcane::Text;

namespace
{
    std::string Needles(int n)
    {
        std::string s;
        for (int i = 0; i < n; ++i) s += "line " + std::to_string(i) + " needle\n";
        return s;
    }
    struct Rig
    {
        ImGuiContext* prev = nullptr;
        ImGuiContext* ctx = nullptr;
        TextBuffer buf{ Rope::FromUtf8(Needles(17)), EolMap() };
        SelectionSet sels;
        Editor::FindBarModel model{ buf };
        Editor::FindBarUiState ui;
        Editor::FindBarFrame frame;
        Editor::FindBarDrawResult last;
        bool closed = false;                                     // any frame asked to close
        Rig()
        {
            prev = ImGui::GetCurrentContext();
            ctx = ImGui::CreateContext();
            ImGui::SetCurrentContext(ctx);
            ImGuiIO& io = ImGui::GetIO();
            io.DisplaySize = ImVec2(1280, 800);
            io.IniFilename = nullptr;
            unsigned char* px = nullptr; int w = 0, h = 0;
            io.Fonts->GetTexDataAsRGBA32(&px, &w, &h);
            frame.selections = &sels;
            frame.wordChars = "A-Za-z0-9_";
            frame.limits.regex.matchLimit = 10000000;
            frame.limits.regex.depthLimit = 100000;
            frame.limits.multilineMaxBytes = 1u << 20;
            frame.lastVisibleRow = 1000;
            frame.maxCursors = 10000;
        }
        ~Rig() { ImGui::DestroyContext(ctx); ImGui::SetCurrentContext(prev); }
        void Frame()
        {
            ImGui::GetIO().DeltaTime = 1.0f / 60.0f;
            ImGui::NewFrame();
            ImGui::SetNextWindowPos(ImVec2(0, 0));
            ImGui::SetNextWindowSize(ImVec2(1000, 200));
            ImGui::Begin("Doc");
            model.Update(frame);
            last = Editor::DrawFindBar(model, frame, ui);
            closed = closed || last.closeRequested;
            ImGui::End();
            ImGui::Render();
        }
        void Settle()
        {
            for (int i = 0; i < 6; ++i) { REQUIRE(model.Worker().WaitIdle(std::chrono::seconds(5))); Frame(); }
        }
        void Key(ImGuiKey key, ImGuiKey mod = ImGuiKey_None)
        {
            ImGuiIO& io = ImGui::GetIO();
            if (mod != ImGuiKey_None) io.AddKeyEvent(mod, true);
            io.AddKeyEvent(key, true);
            Frame();
            io.AddKeyEvent(key, false);
            if (mod != ImGuiKey_None) io.AddKeyEvent(mod, false);
            Frame();
        }
    };
}

TEST_CASE("Find bar: type, Enter, Shift+Enter, Alt+Enter, Escape", "[text-findbar]")
{
    Rig r;
    r.model.Open(false, r.sels);
    r.ui.focusQuery = true;
    r.Frame();
    r.Frame();
    ImGui::GetIO().AddInputCharactersUTF8("needle");
    r.Frame();
    CHECK(r.model.QueryText() == "needle");
    r.Settle();
    REQUIRE(r.model.ActiveMatch().has_value());
    CHECK(r.model.ActiveMatch()->begin == 7);                    // "line 0 needle"
    r.Key(ImGuiKey_Enter);
    r.Settle();
    CHECK(r.model.ActiveMatch()->begin == r.buf.Text().LineStart(1) + 7);
    r.Key(ImGuiKey_Enter, ImGuiMod_Shift);
    r.Settle();
    CHECK(r.model.ActiveMatch()->begin == 7);
    r.Key(ImGuiKey_Enter, ImGuiMod_Alt);
    r.Settle();
    CHECK(r.sels.Size() == 17);                                 // every match is a cursor
    r.ui.focusQuery = true;
    r.Frame();
    r.Key(ImGuiKey_Escape);
    CHECK(r.closed);
}

TEST_CASE("Find bar: above maxCursors, Alt+Enter opens the confirmation and Create cursors applies it", "[text-findbar]")
{
    Rig r;
    r.frame.maxCursors = 3;
    r.model.Open(false, r.sels);
    r.model.SetQueryText("needle");
    r.Settle();
    r.model.SelectAllAsCursors();
    r.Settle();
    REQUIRE(r.model.PendingCursorConfirmation());
    r.model.ConfirmCursors(true);                                // what the modal's button does
    r.Frame();
    CHECK(r.sels.Size() == 17);
    CHECK_FALSE(r.model.PendingCursorConfirmation());
}
