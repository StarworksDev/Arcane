// TE4-9 (spec s5.1): the text area's extras as pure layout functions, and the
// overlay seam the view calls once per visible row.
#include <catch2/catch_test_macros.hpp>
#include <Arcane/Text/Core/TextLayoutExtras.hpp>
#include "TextEditor/Document/TextDocument.hpp"
#include "TextEditor/View/TextViewOverlay.hpp"
#include <imgui.h>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

using namespace Arcane;
using namespace Arcane::Text;

namespace
{
    std::vector<std::pair<std::uint32_t, WhitespaceKind>> Marks(std::string_view line, WhitespaceMode mode,
                                                                std::vector<ByteRange> selected = {})
    {
        std::vector<std::pair<std::uint32_t, WhitespaceKind>> out;
        for (const WhitespaceMark& m : WhitespaceMarks(line, mode, selected)) out.emplace_back(m.byteCol, m.kind);
        return out;
    }
    using Marked = std::vector<std::pair<std::uint32_t, WhitespaceKind>>;
    constexpr WhitespaceKind S = WhitespaceKind::Space, T = WhitespaceKind::Tab;
}

TEST_CASE("Text extras: whitespace marks per mode", "[text-view]")
{
    CHECK(Marks("a b\tc ", WhitespaceMode::None).empty());
    CHECK(Marks("a b\tc ", WhitespaceMode::All) == Marked{ { 1, S }, { 3, T }, { 5, S } });
    CHECK(Marks("a b  c\t", WhitespaceMode::Boundary) == Marked{ { 3, S }, { 4, S }, { 6, T } });   // a single space between words is skipped
    CHECK(Marks("  x", WhitespaceMode::Boundary) == Marked{ { 0, S }, { 1, S } });
    CHECK(Marks("x ", WhitespaceMode::Boundary) == Marked{ { 1, S } });
    CHECK(Marks("a b c", WhitespaceMode::Selection, { { 1, 4 } }) == Marked{ { 1, S }, { 3, S } });
    CHECK(Marks("a b c", WhitespaceMode::Selection).empty());
}

TEST_CASE("Text extras: indentation width and indent-guide columns (blank rows take the smaller neighbour)", "[text-view]")
{
    CHECK(MeasureIndent("    x", 4) == 4u);
    CHECK(MeasureIndent("\t  x", 4) == 6u);
    CHECK(MeasureIndent(" \tx", 4) == 4u);
    CHECK_FALSE(MeasureIndent("   ", 4).has_value());
    CHECK_FALSE(MeasureIndent("", 4).has_value());
    const std::vector<std::optional<std::uint32_t>> indents = { 0u, 4u, std::nullopt, 8u, 4u, std::nullopt };
    const auto g = IndentGuideColumns(indents, std::nullopt, std::nullopt, 4);
    REQUIRE(g.size() == 6);
    CHECK(g[0].empty());
    CHECK(g[1] == std::vector<std::uint32_t>{ 0 });
    CHECK(g[2] == std::vector<std::uint32_t>{ 0 });              // between 4 and 8: min 4
    CHECK(g[3] == std::vector<std::uint32_t>{ 0, 4 });
    CHECK(g[4] == std::vector<std::uint32_t>{ 0 });
    CHECK(g[5].empty());                                          // nothing below: 0
    const auto edge = IndentGuideColumns(std::vector<std::optional<std::uint32_t>>{ std::nullopt }, 8u, 4u, 4);
    CHECK(edge[0] == std::vector<std::uint32_t>{ 0 });           // the rows just outside the view decide
}

TEST_CASE("Text extras: rulers parse from the setting text; the gutter has marker, number and fold columns", "[text-view]")
{
    CHECK(ParseRulers("80, 120,abc, 0, 80,  100") == std::vector<std::uint32_t>{ 80, 100, 120 });
    CHECK(ParseRulers("").empty());
    CHECK(ParseRulers(" 72 ") == std::vector<std::uint32_t>{ 72 });
    const GutterColumns g = ComputeGutterColumns(32.0f, 16.0f);  // TE2's numbers width, then a line-height square each side
    CHECK(g.markerX == 0.0f);
    CHECK(g.markerW == 16.0f);
    CHECK(g.numbersX == 16.0f);
    CHECK(g.numbersW == 32.0f);
    CHECK(g.foldX == 48.0f);
    CHECK(g.foldW == 16.0f);
    CHECK(g.total == 64.0f);
    CHECK(ComputeGutterColumns(0.0f, 16.0f).total == 32.0f);     // line numbers off: markers and folds remain
}

namespace
{
    struct Recorder final : Editor::ITextViewOverlay
    {
        int frames = 0;
        std::vector<std::uint32_t> background, foreground, gutter;
        std::vector<std::string> texts;
        bool rowsAgree = true;
        void BeginFrame(const Editor::TextEditorView&) override
        {
            ++frames;
            background.clear(); foreground.clear(); gutter.clear(); texts.clear();
        }
        void RowBackground(const Editor::TextRowPaint& p) override
        {
            background.push_back(p.bufferRow);
            texts.emplace_back(p.text);
            if (p.view->Display().DisplayRowToBuffer(p.displayRow) != p.bufferRow) rowsAgree = false;
        }
        void RowForeground(const Editor::TextRowPaint& p) override { foreground.push_back(p.bufferRow); }
        void Gutter(const Editor::TextGutterPaint& p) override { gutter.push_back(p.bufferRow); }
    };
}

TEST_CASE("Text view: overlays are called once per visible row, in display order, with the row's text", "[text-view]")
{
    const std::filesystem::path path = std::filesystem::temp_directory_path() / "te4-overlay-seam.txt";
    { std::ofstream(path, std::ios::binary) << "alpha\nbeta\ngamma\n"; }
    std::string error;
    auto doc = Editor::TextDocument::Open(path, Editor::TextDocumentServices{}, error);
    REQUIRE(doc);
    ImGuiContext* prev = ImGui::GetCurrentContext();
    ImGuiContext* ctx = ImGui::CreateContext();
    ImGui::SetCurrentContext(ctx);
    ImGuiIO& io = ImGui::GetIO();
    io.DisplaySize = ImVec2(1280, 800);
    io.IniFilename = nullptr;
    unsigned char* px = nullptr; int w = 0, h = 0;
    io.Fonts->GetTexDataAsRGBA32(&px, &w, &h);
    Recorder rec;
    doc->View().AddOverlay(&rec);
    for (int i = 0; i < 2; ++i)
    {
        io.DeltaTime = 1.0f / 60.0f;
        ImGui::NewFrame();
        ImGui::SetNextWindowSize(ImVec2(900, 600), ImGuiCond_Always);
        bool close = false;
        doc->Draw(close);
        ImGui::Render();
    }
    CHECK(rec.frames == 2);
    CHECK(rec.background == std::vector<std::uint32_t>{ 0, 1, 2, 3 });
    CHECK(rec.foreground == rec.background);
    CHECK(rec.gutter == rec.background);
    CHECK(rec.texts == std::vector<std::string>{ "alpha", "beta", "gamma", "" });
    CHECK(rec.rowsAgree);
    doc->View().RemoveOverlay(&rec);
    doc.reset();
    ImGui::DestroyContext(ctx);
    ImGui::SetCurrentContext(prev);
    std::filesystem::remove(path);
}

TEST_CASE("Text view: SetFirstVisibleDisplayRow reads back while pending, applies at the next Draw, clamps to the last display row", "[text-view]")
{
    const std::filesystem::path path = std::filesystem::temp_directory_path() / "te4-top-row.txt";
    {
        std::ofstream out(path, std::ios::binary);
        for (int i = 0; i < 200; ++i) out << "line " << i << "\n";   // 201 display rows (the empty last one)
    }
    std::string error;
    auto doc = Editor::TextDocument::Open(path, Editor::TextDocumentServices{}, error);
    REQUIRE(doc);
    ImGuiContext* prev = ImGui::GetCurrentContext();
    ImGuiContext* ctx = ImGui::CreateContext();
    ImGui::SetCurrentContext(ctx);
    ImGuiIO& io = ImGui::GetIO();
    io.DisplaySize = ImVec2(1280, 800);
    io.IniFilename = nullptr;
    unsigned char* px = nullptr; int w = 0, h = 0;
    io.Fonts->GetTexDataAsRGBA32(&px, &w, &h);
    const auto frame = [&] {
        io.DeltaTime = 1.0f / 60.0f;
        ImGui::NewFrame();
        ImGui::SetNextWindowSize(ImVec2(900, 600), ImGuiCond_Always);
        bool close = false;
        doc->Draw(close);
        ImGui::Render();
    };
    Editor::TextEditorView& view = doc->View();
    frame();
    CHECK(view.FirstVisibleDisplayRow() == 0u);
    CHECK(view.VisibleRowCount() == view.Facts().visibleRows);
    CHECK(view.VisibleRowCount() > 0u);

    view.SetFirstVisibleDisplayRow(40);
    CHECK(view.FirstVisibleDisplayRow() == 40u);                      // pending: read back before any Draw
    frame();
    CHECK(view.FirstVisibleDisplayRow() == 40u);                      // applied in that frame's geometry
    CHECK(view.Facts().firstVisibleRow == 40u);                       // no folds: buffer row == display row
    CHECK(view.LastVisibleDisplayRow() == 40u + view.VisibleRowCount() - 1u);

    view.SetFirstVisibleDisplayRow(100000);
    CHECK(view.FirstVisibleDisplayRow() == 100000u);                  // pending values are not clamped
    frame();
    CHECK(view.FirstVisibleDisplayRow() == view.Display().DisplayRowCount() - 1u);   // clamped at Draw: 200

    doc.reset();
    ImGui::DestroyContext(ctx);
    ImGui::SetCurrentContext(prev);
    std::filesystem::remove(path);
}
// The folded-file clamp (a request past the end lands on DisplayRowCount() - 1
// of the FOLDED map) is in TE4-12's tests: folds on the model arrive there.
