// Text editor TE2-14 (spec s3.4, s5.1): the pure gesture machine over a fake
// geometry (10 px per byte), then the view on a bare ImGui context.
#include <catch2/catch_test_macros.hpp>

#include "TextEditor/View/TextEditorView.hpp"
#include "TextEditor/View/TextMouse.hpp"

#include <imgui.h>
#include <imgui_internal.h>

#include <algorithm>
#include <functional>
#include <string>
#include <vector>

using namespace Arcane::Editor;
using Arcane::Text::ByteRange;
using Arcane::Text::Rope;
using Arcane::Text::Selection;

namespace
{
    const Rope kRope = Rope::FromUtf8("alpha beta\ngamma delta\n\nlast");

    // The mouse's wordAt exactly as the view builds it: TE1's
    // TextCommands::WordRangeAt over the model, a caret when not on a word.
    std::function<ByteRange(Arcane::Text::ByteOffset)> WordAtOf(TextModel& model)
    {
        return [&model](Arcane::Text::ByteOffset o)
        {
            return Arcane::Text::TextCommands(model.buffer, model.selections, DefaultEditContext(model))
                .WordRangeAt(o)
                .value_or(ByteRange{ o, o });
        };
    }

    TextModel& WordModel()
    {
        static TextModel model(kRope);   // the same text the fake geometry walks
        return model;
    }

    MouseModel FakeModel()
    {
        MouseModel m;
        m.wordAt = WordAtOf(WordModel());
        m.lineWithBreak = [](std::uint32_t row)
        {
            const auto end = row + 1 < kRope.LineCount() ? kRope.LineStart(row + 1) : kRope.Size();
            return ByteRange{ kRope.LineStart(row), end };
        };
        m.offsetAtRowX = [](std::uint32_t row, float x)
        {
            const auto len = kRope.LineEnd(row) - kRope.LineStart(row);
            const auto col = std::min<std::uint64_t>(len, static_cast<std::uint64_t>(std::max(0.0f, x) / 10.0f + 0.5f));
            return kRope.LineStart(row) + col;
        };
        return m;
    }

    MouseHit Hit(std::uint32_t row, std::uint32_t col)
    {
        return MouseHit{ kRope.LineStart(row) + col, row, static_cast<float>(col) * 10.0f };
    }

    std::vector<std::pair<std::uint64_t, std::uint64_t>> Pairs(const std::vector<Selection>& sels)
    {
        std::vector<std::pair<std::uint64_t, std::uint64_t>> out;
        for (const Selection& s : sels) out.emplace_back(s.anchor, s.head);
        return out;
    }

    using P = std::vector<std::pair<std::uint64_t, std::uint64_t>>;
}

TEST_CASE("text mouse: double-click word ranges come from TextCommands::WordRangeAt; off a word, a caret", "[text-view]")
{
    const auto beta = WordAtOf(WordModel());
    CHECK(beta(7) == ByteRange{ 6, 10 });                  // inside "beta"
    CHECK(beta(10) == ByteRange{ 6, 10 });                 // at the line end: the word that ends there

    TextModel model(Rope::FromUtf8("caf\xC3\xA9  x.y a\xE9z"));
    const auto wordAt = WordAtOf(model);
    CHECK(wordAt(1) == ByteRange{ 0, 5 });                 // "cafe-acute": a non-ASCII letter is a word character
    CHECK(wordAt(6) == ByteRange{ 6, 6 });                 // between two spaces: no word, a caret
    CHECK(wordAt(13) == ByteRange{ 13, 14 });              // an invalid byte is never a word character (spec s3.5)

    TextModel empty(Rope::FromUtf8(""));
    CHECK(WordAtOf(empty)(0) == ByteRange{ 0, 0 });
}

TEST_CASE("text mouse: click, drag, shift+click", "[text-view]")
{
    const MouseModel m = FakeModel();
    TextMouseGesture g;
    const std::vector<Selection> none{ Selection{ 0, 0, 0, std::nullopt } };
    g.Press(Hit(0, 2), 1, false, false, false, none, m);
    CHECK(g.Active());
    CHECK(g.Mode() == DragMode::Char);
    g.Drag(Hit(1, 3), m);
    CHECK(Pairs(g.Preview()) == P{ { 2, 14 } });
    CHECK(Pairs(g.Release()) == P{ { 2, 14 } });
    CHECK_FALSE(g.Active());

    const std::vector<Selection> current{ Selection{ 0, 2, 4, std::nullopt } };
    g.Press(Hit(1, 0), 1, false, true, false, current, m);   // Shift+click extends the primary from its anchor
    CHECK(Pairs(g.Release()) == P{ { 2, 11 } });
}

TEST_CASE("text mouse: double-click words and triple-click lines, extended by dragging", "[text-view]")
{
    const MouseModel m = FakeModel();
    TextMouseGesture g;
    const std::vector<Selection> none{ Selection{ 0, 0, 0, std::nullopt } };
    g.Press(Hit(0, 7), 2, false, false, false, none, m);
    CHECK(g.Mode() == DragMode::Word);
    CHECK(Pairs(g.Preview()) == P{ { 6, 10 } });
    g.Drag(Hit(1, 2), m);                                   // into "gamma": beta..gamma
    CHECK(Pairs(g.Release()) == P{ { 6, 16 } });

    g.Press(Hit(1, 2), 2, false, false, false, none, m);
    g.Drag(Hit(0, 1), m);                                   // backwards into "alpha": reversed
    CHECK(Pairs(g.Release()) == P{ { 16, 0 } });

    g.Press(Hit(1, 4), 3, false, false, false, none, m);
    CHECK(g.Mode() == DragMode::Line);
    CHECK(Pairs(g.Preview()) == P{ { 11, 23 } });           // the line with its break
    g.Drag(Hit(2, 0), m);
    CHECK(Pairs(g.Release()) == P{ { 11, 24 } });
}

TEST_CASE("text mouse: Ctrl+click adds a cursor, removes one it lands on, never leaves none", "[text-view]")
{
    const MouseModel m = FakeModel();
    TextMouseGesture g;
    std::vector<Selection> current{ Selection{ 0, 1, 1, std::nullopt } };
    g.Press(Hit(1, 2), 1, true, false, false, current, m);
    current = g.Release();
    CHECK(Pairs(current) == P{ { 1, 1 }, { 13, 13 } });   // the new cursor last: it becomes primary

    g.Press(Hit(0, 1), 1, true, false, false, current, m);  // on the existing caret: remove it
    current = g.Release();
    CHECK(Pairs(current) == P{ { 13, 13 } });

    current = { Selection{ 0, 6, 10, std::nullopt }, Selection{ 0, 13, 13, std::nullopt } };
    g.Press(Hit(0, 8), 1, true, false, false, current, m);  // inside a selection: remove that selection
    CHECK(Pairs(g.Release()) == P{ { 13, 13 } });

    current = { Selection{ 0, 13, 13, std::nullopt } };
    g.Press(Hit(1, 2), 1, true, false, false, current, m);  // removing the only cursor keeps it
    CHECK(Pairs(g.Release()) == P{ { 13, 13 } });

    g.Press(Hit(0, 7), 2, true, false, false, current, m);  // Ctrl+double-click adds a word
    CHECK(Pairs(g.Release()) == P{ { 13, 13 }, { 6, 10 } });
}

TEST_CASE("text mouse: Alt+drag selects a column, one selection per row, carets on short rows", "[text-view]")
{
    const MouseModel m = FakeModel();
    TextMouseGesture g;
    const std::vector<Selection> none{ Selection{ 0, 0, 0, std::nullopt } };
    g.Press(Hit(0, 1), 1, false, false, true, none, m);
    CHECK(g.Mode() == DragMode::Column);
    g.Drag(MouseHit{ kRope.LineStart(2), 2, 30.0f }, m);   // rows 0..2, x 10..30
    CHECK(Pairs(g.Release()) == P{ { 1, 3 }, { 12, 14 }, { 23, 23 } });

    g.Press(MouseHit{ kRope.LineStart(1) + 3, 1, 30.0f }, 1, false, false, true, none, m);
    g.Drag(Hit(0, 1), m);                                   // up and to the left: reversed, bottom-up order kept sorted
    CHECK(Pairs(g.Release()) == P{ { 3, 1 }, { 14, 12 } });
}

TEST_CASE("text mouse: the view selects a word on double-click and a column on Alt+drag", "[text-view]")
{
    ImGuiContext* prev = ImGui::GetCurrentContext();
    ImGuiContext* ctx = ImGui::CreateContext();
    ImGui::SetCurrentContext(ctx);
    ImGuiIO& io = ImGui::GetIO();
    io.DisplaySize = ImVec2(1024, 768);
    io.IniFilename = nullptr;
    unsigned char* px = nullptr;
    int w = 0, h = 0;
    io.Fonts->GetTexDataAsRGBA32(&px, &w, &h);
    TextModel model(Rope::FromUtf8("alpha beta\ngamma delta\n"));
    TextEditorView view(model);
    float advance = 0.0f;
    const auto frame = [&]
    {
        io.DeltaTime = 1.0f / 60.0f;
        ImGui::NewFrame();
        ImGui::SetNextWindowPos(ImVec2(0, 0));
        ImGui::SetNextWindowSize(ImVec2(600, 400));
        ImGui::Begin("doc", nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoSavedSettings);
        view.Draw("##tv", ImVec2(0, 0), false);
        advance = ImGui::GetFontBaked()->GetCharAdvance('x');
        ImGui::End();
        ImGui::Render();
    };
    frame();
    const TextViewFacts f = view.Facts();
    const auto at = [&](int col, int row) { return ImVec2(f.textOrigin.x + advance * (static_cast<float>(col) + 0.3f), f.textOrigin.y + f.lineHeight * (static_cast<float>(row) + 0.5f)); };

    io.AddMousePosEvent(at(7, 0).x, at(7, 0).y);
    frame();
    for (int click = 0; click < 2; ++click)
    {
        io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
        frame();
        io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
        frame();
    }
    CHECK(model.selections.Size() == 1u);
    CHECK(std::min(model.selections.Primary().anchor, model.selections.Primary().head) == 6u);
    CHECK(std::max(model.selections.Primary().anchor, model.selections.Primary().head) == 10u);

    io.AddKeyEvent(ImGuiMod_Alt, true);
    io.AddMousePosEvent(at(1, 0).x, at(1, 0).y);
    frame();
    io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
    frame();
    io.AddMousePosEvent(at(3, 1).x, at(3, 1).y);
    frame();
    io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
    frame();
    io.AddKeyEvent(ImGuiMod_Alt, false);
    frame();
    CHECK(model.selections.Size() == 2u);
    ImGui::DestroyContext(ctx);
    ImGui::SetCurrentContext(prev);
}
