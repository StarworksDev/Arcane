// TE4-2 (spec s7 items 2-3): the text document's rows -- the spec's chords,
// conflict-free as shipped, Ctrl+D shadows edit.duplicate and Home shadows
// Frame All while a text document holds focus.
#include <catch2/catch_test_macros.hpp>
#include "Input/EditorActionTable.hpp"
#include "Input/EditorActions.hpp"
#include "TextEditor/TextActionTable.hpp"
#include <Arcane/Config/CVarRegistry.hpp>
#include <Arcane/Input/InputSnapshot.hpp>
#include <Arcane/Input/KeyLayout.hpp>
#include <imgui.h>
#include <initializer_list>
#include <map>
#include <set>
#include <string>

using namespace Arcane::Editor;
namespace Keys = Arcane::Keys;

namespace
{
    Arcane::InputSnapshot Snap(std::initializer_list<std::uint32_t> scancodes)
    {
        Arcane::InputSnapshot s;
        for (std::uint32_t sc : scancodes)
        {
            s.SetScancode(sc);
            if (const std::int32_t kc = Arcane::QwertyKeyLayout().KeycodeFor(sc)) s.AddKeycode(static_cast<std::uint32_t>(kc));
        }
        return s;
    }

    struct GuiRig
    {
        ImGuiContext* prev = nullptr;
        ImGuiContext* ctx = nullptr;
        GuiRig()
        {
            prev = ImGui::GetCurrentContext();
            ctx = ImGui::CreateContext();
            ImGui::SetCurrentContext(ctx);
            ImGuiIO& io = ImGui::GetIO();
            io.DisplaySize = ImVec2(800, 600);
            io.IniFilename = nullptr;
            unsigned char* px = nullptr; int w = 0, h = 0;
            io.Fonts->GetTexDataAsRGBA32(&px, &w, &h);
        }
        ~GuiRig() { ImGui::DestroyContext(ctx); ImGui::SetCurrentContext(prev); }
    };
}

TEST_CASE("Text action table: every row is a TextDocument row with the spec's chord", "[text-actions]")
{
    const std::map<std::string_view, std::string_view> spec = {
        { "text.wordLeft", "Ctrl+Left" }, { "text.wordRight", "Ctrl+Right" },
        { "text.selectWordLeft", "Ctrl+Shift+Left" }, { "text.selectWordRight", "Ctrl+Shift+Right" },
        { "text.lineStart", "Home" }, { "text.lineEnd", "End" },
        { "text.documentStart", "Ctrl+Home" }, { "text.documentEnd", "Ctrl+End" },
        { "text.pageUp", "PageUp" }, { "text.pageDown", "PageDown" },
        { "text.addNextMatch", "Ctrl+D" }, { "text.selectAllMatches", "Alt+F3" },
        { "text.splitSelectionIntoLines", "Ctrl+Shift+L" },
        { "text.addCursorAbove", "Ctrl+Alt+Up" }, { "text.addCursorBelow", "Ctrl+Alt+Down" },
        { "text.selectLine", "Ctrl+L" }, { "text.duplicateLine", "Ctrl+Shift+D" }, { "text.deleteLine", "Ctrl+Shift+K" },
        { "text.moveLineUp", "Alt+Up" }, { "text.moveLineDown", "Alt+Down" },
        { "text.indent", "Tab" }, { "text.outdent", "Shift+Tab" }, { "text.indentAlt", "Ctrl+]" }, { "text.outdentAlt", "Ctrl+[" },
        { "text.toggleLineComment", "Ctrl+/" }, { "text.toggleBlockComment", "Ctrl+Shift+/" }, { "text.joinLines", "Ctrl+J" },
        { "text.find", "Ctrl+F" }, { "text.replace", "Ctrl+H" }, { "text.findNext", "F3" }, { "text.findPrevious", "Shift+F3" },
        { "text.goToLine", "Ctrl+G" }, { "text.fold", "Ctrl+Shift+[" }, { "text.unfold", "Ctrl+Shift+]" },
        { "text.goToMatchingBracket", "Ctrl+M" },
        { "text.toggleBookmark", "Ctrl+F2" }, { "text.nextBookmark", "F2" }, { "text.previousBookmark", "Shift+F2" },
    };
    std::set<std::string_view> ids;
    std::size_t index = 0;
    for (const TextActionRow& row : kTextActionTable)
    {
        INFO(row.desc.id);
        CHECK(row.desc.id.starts_with("text."));
        CHECK(row.desc.context == ActionContext::TextDocument);
        CHECK_FALSE(row.desc.displayName.empty());
        CHECK(ids.insert(row.desc.id).second);
        CHECK(static_cast<std::size_t>(row.action) == index);            // the enum IS the table order
        CHECK(FindTextAction(row.action) == &row);
        const auto chord = ParseKeyChord(row.desc.defaultChord);
        REQUIRE(chord.has_value());
        CHECK_FALSE(ReservedChordReason(*chord).has_value());
        const bool unboundByDesign = row.desc.id == "text.convertLineEndings";
        CHECK(chord->Bound() == !unboundByDesign);
        if (const auto it = spec.find(row.desc.id); it != spec.end())
            CHECK(FormatKeyChord(*chord) == FormatKeyChord(*ParseKeyChord(it->second)));
        ++index;
    }
    CHECK(kTextActionTable.size() == static_cast<std::size_t>(TextAction::Count));
    for (const auto& [id, chord] : spec) { INFO(id); CHECK(ids.contains(id)); }
    for (const EditorActionDesc& d : kEditorActionTable) { INFO(d.id); CHECK_FALSE(ids.contains(d.id)); }
}

TEST_CASE("Text action table: registered with the editor's table, nothing in conflict, no undesigned same-context overlap", "[text-actions]")
{
    Arcane::CVarRegistry reg;
    EditorActions actions(reg);
    RegisterEditorActions(actions);
    for (const TextActionRow& row : kTextActionTable)
    {
        INFO(row.desc.id);
        CHECK_FALSE(reg.Find("editor.keys." + std::string(row.desc.id)).IsStale());
        CHECK(actions.ConflictsOf(row.desc.id).empty());
    }
    for (const TextActionRow& a : kTextActionTable)
        for (const TextActionRow& b : kTextActionTable)
        {
            if (a.desc.id >= b.desc.id) continue;
            const auto ca = ParseKeyChord(a.desc.defaultChord), cb = ParseKeyChord(b.desc.defaultChord);
            INFO(a.desc.id << " vs " << b.desc.id);
            CHECK_FALSE(SameKey(*ca, *cb));
        }
}

TEST_CASE("Text action table: Ctrl+D is Add Next Match in a focused text document and edit.duplicate elsewhere (spec s7 item 3)", "[text-actions]")
{
    Arcane::CVarRegistry reg;
    EditorActions actions(reg);
    RegisterEditorActions(actions);
    GuiRig gui;
    ImGuiIO& io = ImGui::GetIO();
    bool addNext = false, duplicate = false, lineStart = false, frameAll = false;
    const auto frame = [&](std::initializer_list<std::uint32_t> sc, bool textFocused)
    {
        const Arcane::InputSnapshot s = Snap(sc);
        ActionFrameInput in; in.snap = &s; in.dt = 1.0 / 60.0;
        actions.BeginFrame(in);
        io.DeltaTime = 1.0f / 60.0f;
        ImGui::NewFrame();
        if (textFocused) actions.MarkContextActive(ActionContext::TextDocument);   // what DispatchTextActions does (TE4-24)
        addNext = actions.Pressed("text.addNextMatch");
        duplicate = actions.Pressed("edit.duplicate");
        lineStart = actions.Pressed("text.lineStart");
        frameAll = actions.Pressed("editor.view.frameAll");
        ImGui::Render();
    };
    const auto ctrlD = [&](bool down)
    {
        io.AddKeyEvent(ImGuiMod_Ctrl, down);
        io.AddKeyEvent(ImGuiKey_LeftCtrl, down);
        io.AddKeyEvent(ImGuiKey_D, down);
    };
    frame({}, true);
    ctrlD(true);
    frame({ Keys::kScanLCtrl, Keys::ScanLetter('D') }, true);
    CHECK(addNext);
    CHECK_FALSE(duplicate);        // shadowed by specificity, as graph.duplicate shadows it in the graph
    ctrlD(false);
    frame({}, false);
    frame({}, false);              // two frames: the context bit ages out (now | prev)
    ctrlD(true);
    frame({ Keys::kScanLCtrl, Keys::ScanLetter('D') }, false);
    CHECK(duplicate);              // no text document focused: Duplicate fires
    ctrlD(false);
    frame({}, true);
    io.AddKeyEvent(ImGuiKey_Home, true);
    frame({ Keys::kScanHome }, true);
    CHECK(lineStart);
    CHECK_FALSE(frameAll);         // Home in a text document never frames the scene
    io.AddKeyEvent(ImGuiKey_Home, false);
    CHECK(actions.ConflictsOf("text.addNextMatch").empty());   // both default: a designed shadow, not a conflict
    CHECK(actions.ConflictsOf("text.lineStart").empty());
}
