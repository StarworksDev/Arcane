// TE4-12 (spec s3.6, s4.6): folding from the keyboard and the gutter, through
// the view's DisplayMap; a caret never sits in hidden rows; folds follow edits.
#include <catch2/catch_test_macros.hpp>
#include <Arcane/Text/Core/FoldActions.hpp>
#include <Arcane/Text/Core/TextCommands.hpp>
#include "TextEditor/Document/TextDocument.hpp"
#include "TextEditor/View/GutterOverlays.hpp"
#include "TextEditor/View/TextEditorView.hpp"
#include "TextEditor/View/TextModel.hpp"
#include <imgui.h>
#include <filesystem>
#include <fstream>
#include <string>

using namespace Arcane;
using namespace Arcane::Text;

TEST_CASE("Folding: the innermost foldable region around a row; fold / unfold at the cursors", "[text-fold]")
{
    Editor::TextModel m(Rope::FromUtf8("a\n  b\n  c\nd\n  e\n"));
    const Rope& rope = m.buffer.Text();
    SyncDisplay(m.folds, m.display, rope);
    CHECK(m.folds.FoldableAt(rope, 0, 4) == FoldRange{ 0, 2 });   // TE3-19's member is the one foldable query
    CHECK_FALSE(m.folds.FoldableAt(rope, 1, 4).has_value());
    CHECK(InnermostFoldHeader(m.folds, rope, 0, 4) == 0u);       // a header is inside its own region
    CHECK(InnermostFoldHeader(m.folds, rope, 1, 4) == 0u);
    CHECK(InnermostFoldHeader(m.folds, rope, 2, 4) == 0u);
    CHECK(InnermostFoldHeader(m.folds, rope, 3, 4) == 3u);
    CHECK(InnermostFoldHeader(m.folds, rope, 4, 4) == 3u);
    CHECK_FALSE(InnermostFoldHeader(m.folds, rope, 5, 4).has_value());

    m.selections.SetSingle(rope.LineStart(2) + 1, rope.LineStart(2) + 1);
    TextCommands cmd(m.buffer, m.selections);                     // carets leave a new fold through TextCommands (spec s2.1)
    CHECK(FoldCommands::FoldAtCursors(m.folds, m.display, cmd, 4));
    CHECK(m.folds.IsFoldedAt(rope, 0));
    CHECK(m.display.DisplayRowCount() == 4);
    CHECK(m.selections.Primary().head == rope.LineEnd(0));     // the caret left the hidden rows
    CHECK(FoldCommands::UnfoldAtCursors(m.folds, m.display, m.selections, rope));
    CHECK_FALSE(m.folds.IsFoldedAt(rope, 0));
    CHECK(m.display.DisplayRowCount() == 6);
}

TEST_CASE("Folding: toggling a header, revealing a caret that lands in a fold, folds follow an edit above", "[text-fold]")
{
    Editor::TextModel m(Rope::FromUtf8("a\n  b\n  c\nd\n  e\n"));
    SyncDisplay(m.folds, m.display, m.buffer.Text());
    CHECK(FoldCommands::ToggleFoldAt(m.folds, m.display, m.buffer.Text(), 3, 4));
    CHECK(m.folds.IsFoldedAt(m.buffer.Text(), 3));
    CHECK_FALSE(FoldCommands::ToggleFoldAt(m.folds, m.display, m.buffer.Text(), 1, 4));   // not a header
    m.selections.SetSingle(0, 0);
    TextCommands(m.buffer, m.selections).InsertText("top\n");    // a row inserted above: the fold moves down with its text
    CHECK(m.folds.IsFoldedAt(m.buffer.Text(), 4));
    const Rope& rope = m.buffer.Text();
    m.selections.SetSingle(rope.LineStart(5), rope.LineStart(5));   // a goto / a find landed inside the fold
    CHECK(FoldCommands::RevealSelections(m.folds, m.display, m.selections, rope));
    CHECK_FALSE(m.folds.IsFoldedAt(rope, 4));
    CHECK_FALSE(FoldCommands::RevealSelections(m.folds, m.display, m.selections, rope));   // nothing left to reveal
}

TEST_CASE("Folding: a click on the fold column toggles; the marker column and non-headers are not consumed", "[text-fold]")
{
    Editor::TextModel m(Rope::FromUtf8("a\n  b\n  c\nd\n  e\n"));
    SyncDisplay(m.folds, m.display, m.buffer.Text());
    Editor::FoldGutterOverlay overlay(m, [] { return 4u; });
    const GutterColumns cols = ComputeGutterColumns(32.0f, 16.0f);
    CHECK(overlay.GutterClicked({ 0, cols.foldX + 1.0f, ImGuiMouseButton_Left, cols }));
    CHECK(m.folds.IsFoldedAt(m.buffer.Text(), 0));
    CHECK(overlay.GutterClicked({ 0, cols.foldX + 1.0f, ImGuiMouseButton_Left, cols }));
    CHECK_FALSE(m.folds.IsFoldedAt(m.buffer.Text(), 0));
    CHECK_FALSE(overlay.GutterClicked({ 0, cols.markerX + 1.0f, ImGuiMouseButton_Left, cols }));
    CHECK_FALSE(overlay.GutterClicked({ 1, cols.foldX + 1.0f, ImGuiMouseButton_Left, cols }));
    CHECK_FALSE(overlay.GutterClicked({ 0, cols.foldX + 1.0f, ImGuiMouseButton_Right, cols }));
}

TEST_CASE("Folding: FoldAll folds every region (nested too) and moves carets out; UnfoldAll opens them all", "[text-fold]")
{
    // rows: 0 "a", 1 "  b", 2 "    c", 3 "  d", 4 "e", 5 "  f", 6 "" -- regions {0,3}, {1,2}, {4,5}
    Editor::TextModel m(Rope::FromUtf8("a\n  b\n    c\n  d\ne\n  f\n"));
    m.SyncDisplay();
    const Rope& rope = m.buffer.Text();
    m.selections.SetSingle(rope.LineStart(2) + 4, rope.LineStart(2) + 4);
    TextCommands cmd(m.buffer, m.selections);
    CHECK(FoldCommands::FoldAll(m.folds, m.display, cmd, 4));
    CHECK(m.folds.IsFoldedAt(rope, 0));
    CHECK(m.folds.IsFoldedAt(rope, 1));                            // the inner region is folded too (vim zM)
    CHECK(m.folds.IsFoldedAt(rope, 4));
    CHECK(m.display.DisplayRowCount() == 3u);                      // rows 0, 4, 6 stay visible
    CHECK(m.selections.Primary().head == rope.LineEnd(0));        // the caret left the hidden rows
    CHECK_FALSE(FoldCommands::FoldAll(m.folds, m.display, cmd, 4));   // nothing new to fold

    CHECK(FoldCommands::UnfoldAll(m.folds, m.display, rope));
    CHECK(m.folds.Folded(rope).empty());
    CHECK(m.display.DisplayRowCount() == 7u);
    CHECK_FALSE(FoldCommands::UnfoldAll(m.folds, m.display, rope));  // nothing folded
}

TEST_CASE("Folding: TextModel::SyncDisplay follows a fold made directly on the FoldModel (no version change)", "[text-fold]")
{
    Editor::TextModel m(Rope::FromUtf8("a\n  b\n  c\nd\n"));
    m.SyncDisplay();
    const std::uint64_t version = m.buffer.Version();
    CHECK(m.display.DisplayRowCount() == 5u);
    REQUIRE(m.folds.Fold(m.buffer.Text(), FoldRange{ 0, 2 }, FoldSource::Manual));   // vim zf / TE6-17's restore path
    m.SyncDisplay();
    CHECK(m.buffer.Version() == version);
    CHECK(m.display.DisplayRowCount() == 3u);
    m.folds.UnfoldAll();
    m.SyncDisplay();
    CHECK(m.display.DisplayRowCount() == 5u);
}

TEST_CASE("Folding: a top-row request past the end clamps to the FOLDED map's last display row (TE4-9's SetFirstVisibleDisplayRow)", "[text-fold][text-view]")
{
    const std::filesystem::path path = std::filesystem::temp_directory_path() / "te4-fold-top-row.txt";
    {
        std::ofstream out(path, std::ios::binary);
        out << "root\n";
        for (int i = 0; i < 150; ++i) out << "    child " << i << "\n";   // rows 1..150 fold under row 0
        for (int i = 0; i < 49; ++i) out << "tail " << i << "\n";        // rows 151..199, then the empty row 200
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
    REQUIRE(FoldCommands::ToggleFoldAt(view.Folds(), view.Display(), view.Buffer().Text(), 0, 4));
    CHECK(view.Display().DisplayRowCount() == 51u);                 // 201 rows, 150 hidden
    view.SetFirstVisibleDisplayRow(100000);
    frame();
    CHECK(view.FirstVisibleDisplayRow() == 50u);                     // DisplayRowCount() - 1 of the folded map
    CHECK(view.Display().DisplayRowToBuffer(view.FirstVisibleDisplayRow()) == 200u);
    doc.reset();
    ImGui::DestroyContext(ctx);
    ImGui::SetCurrentContext(prev);
    std::filesystem::remove(path);
}
