#include <catch2/catch_test_macros.hpp>

#include "Helpers/TestEnvironment.hpp"
#include <Arcane/Text/Core/TextCommands.hpp>
#include "TextEditor/Document/TextDocument.hpp"
#include <Arcane/Text/Syntax/HighlightWorker.hpp>
#include "TextEditor/View/TextSyntaxService.hpp"

#include <imgui.h>

#include <fstream>
#include <memory>
#include <string>
#include <vector>

using namespace Arcane;
namespace fs = std::filesystem;

namespace
{
    void Write(const fs::path& p, std::string_view text)
    {
        fs::create_directories(p.parent_path());
        std::ofstream out(p, std::ios::binary | std::ios::trunc);
        out << text;
    }

    constexpr std::string_view kGood = R"({"format":"arcsyntax","version":1,"name":"Test","scope":"source.t","files":[".tst"],
        "patterns":[{"match":"//.*$","scope":"comment.line.t"},{"match":"[0-9]+","scope":"constant.numeric.t"}]})";

    // Draws `doc` for `frames` frames on a bare ImGui context (TE2-15's headless pattern).
    void DrawFrames(Editor::TextDocument& doc, int frames)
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
        for (int i = 0; i < frames; ++i)
        {
            io.DeltaTime = 1.0f / 60.0f;
            ImGui::NewFrame();
            bool close = false;
            doc.Draw(close);
            ImGui::Render();
        }
        ImGui::DestroyContext(ctx);
        ImGui::SetCurrentContext(prev);
    }

    std::unique_ptr<Editor::TextDocument> OpenWith(const fs::path& p, Editor::TextDocumentServices services)
    {
        std::string error;
        auto doc = Editor::TextDocument::Open(p, std::move(services), error);
        INFO(error);
        REQUIRE(doc != nullptr);
        return doc;
    }
}

TEST_CASE("TextDocument: without a syntax service there is no highlighting", "[text-view]")
{
    Test::TempDir dir("syntax_doc_none");
    Write(dir.path / "a.tst", "12 // c\n");
    auto doc = OpenWith(dir.path / "a.tst", {});
    CHECK(doc->Highlight() == nullptr);
    doc->SetLanguage("Test");   // a no-op, not a crash
    DrawFrames(*doc, 2);
    CHECK(doc->Highlight() == nullptr);
}

TEST_CASE("TextDocument: the syntax service detects, and the view asks the cache for its visible rows", "[text-view]")
{
    Test::TempDir dir("syntax_doc_view");
    Write(dir.path / "engine" / "Test.arcsyntax", kGood);
    Write(dir.path / "a.tst", "12 // c\nx\n");
    Editor::TextSyntaxService svc(std::make_unique<Text::ManualHighlightExecutor>(), dir.path / "engine");
    Editor::TextDocumentServices services;
    services.syntax = &svc;
    auto doc = OpenWith(dir.path / "a.tst", services);
    REQUIRE(doc->Highlight() != nullptr);
    REQUIRE(doc->Highlight()->Grammar() != nullptr);
    CHECK(doc->Highlight()->Grammar()->Name() == "Test");
    CHECK(doc->Highlight()->Peek(0) == nullptr);   // nothing tokenized before a frame
    DrawFrames(*doc, 2);
    const Text::LineTokens* row = doc->Highlight()->Peek(0);   // tokenized because the view's colour runs asked
    REQUIRE(row != nullptr);
    CHECK_FALSE(row->runs.empty());
    doc->SetLanguage("Plain Text");
    CHECK(doc->Highlight()->Grammar()->Name() == "Plain Text");
}

TEST_CASE("TextDocument: the grammar-reload step reloads a grammar saved in the editor", "[text-view]")
{
    // The step ComposeTextAfterSave (TE6-12) calls with the saved document (plan rev 2 D-R7). TE3-30 assigns no
    // afterSave and adds nothing to Save(); the composition itself is tested by TE6-12's F4 test.
    Test::TempDir dir("syntax_doc_save");
    const fs::path grammar = dir.path / "engine" / "Test.arcsyntax";
    Write(grammar, kGood);
    Editor::TextSyntaxService svc(std::make_unique<Text::ManualHighlightExecutor>(), dir.path / "engine");
    Editor::TextDocumentServices services;
    services.syntax = &svc;
    auto doc = OpenWith(grammar, services);
    const std::uint64_t gen = svc.Registry().Generation();
    Text::TextCommands(doc->Buffer(), doc->Model().selections).InsertText(" ");   // leading whitespace: still valid JSON
    REQUIRE(doc->Dirty());
    REQUIRE(doc->Save());
    CHECK(svc.Registry().Generation() == gen);   // Save() alone never reaches the service
    svc.NotifySaved(doc->CanonicalPath());       // the step, called as the composition calls it
    CHECK(svc.Registry().Generation() > gen);    // the saved grammar was re-read
    CHECK(svc.Registry().Find("Test") != svc.Registry().PlainText());
}

// Review finding 3: the view applies input INSIDE Draw, after the frame's one
// BeginFrame/Sync. A row asked for in the same frame as an edit must see the
// edited buffer's tokens, not the previous version's.
TEST_CASE("TextDocument: row colours asked after an edit in the same frame come from the edited text", "[text-view]")
{
    Test::TempDir dir("syntax_doc_stale");
    Write(dir.path / "engine" / "Test.arcsyntax", kGood);
    Write(dir.path / "a.tst", "12 // c\nx\n");
    Editor::TextSyntaxService svc(std::make_unique<Text::ManualHighlightExecutor>(), dir.path / "engine");
    Editor::TextDocumentServices services;
    services.syntax = &svc;
    auto doc = OpenWith(dir.path / "a.tst", services);
    DrawFrames(*doc, 2);   // the cache is synced at the opened version

    ImGuiContext* prev = ImGui::GetCurrentContext();
    ImGuiContext* ctx = ImGui::CreateContext();
    ImGui::SetCurrentContext(ctx);
    ImGuiIO& io = ImGui::GetIO();
    io.DisplaySize = ImVec2(1024, 768);
    io.IniFilename = nullptr;
    unsigned char* px = nullptr;
    int w = 0, h = 0;
    io.Fonts->GetTexDataAsRGBA32(&px, &w, &h);
    ImGui::NewFrame();

    // A new first line "x\n" pushes "12 // c" down to row 1 (an Enter / paste inside this frame's Draw).
    Text::TextCommands(doc->Buffer(), doc->Model().selections).InsertText("x\n");
    REQUIRE(doc->Highlight()->SyncedVersion() != doc->Buffer().Version());

    std::vector<Editor::ViewColorRun> out;
    REQUIRE(doc->View().RowColorRuns()(1, out));                 // the moved row
    CHECK(doc->Highlight()->SyncedVersion() == doc->Buffer().Version());
    CHECK(out.size() > 1u);                                      // number, space, comment: not the old row 1 ("x", one run)

    ImGui::EndFrame();
    ImGui::DestroyContext(ctx);
    ImGui::SetCurrentContext(prev);
}
