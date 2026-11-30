// Tests/ArcaneTests/src/Text/ExternalAssetReloadTest.cpp
// s5.4: a reload under a CLEAN dedicated editor clears that document's undo
// history (anchor re-minted + pruned) and shows the toolbar note; under a
// DIRTY one it raises the conflict banner and loses neither side.
#include <catch2/catch_test_macros.hpp>

#include "Documents/DiskSnapshot.hpp"
#include "Documents/DocumentHost.hpp"
#include "Documents/ExternalAssetReload.hpp"
#include "Documents/ExternalChangeStrip.hpp"

#include <Arcane/Edit/Command.hpp>
#include <Arcane/Edit/CommandStack.hpp>
#include <Astra/Registry/Registry.hpp>

#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <system_error>
#include <utility>

using namespace Arcane;
using namespace Arcane::Editor;

namespace
{
    struct Step final : ICommand
    {
        std::weak_ptr<int> anchor;
        int* destroyed = nullptr;   // bumped when the stack actually frees this step
        explicit Step(std::weak_ptr<int> a, int* d = nullptr) : anchor(std::move(a)), destroyed(d) {}
        ~Step() override { if (destroyed) ++*destroyed; }
        void Undo() override {}
        void Redo() override {}
        const char* Label() const override { return "doc step"; }
        bool AffectsScene() const override { return false; }
        bool IsExpired() const override { return anchor.expired(); }
    };

    // A dedicated-editor stand-in: "disk" is a string the test changes.
    struct FakeDoc final : EditorDocument
    {
        Guid guid = Guid::Generate();
        std::string title = "fake";
        std::string memory = "v1", saved = "v1", disk = "v1";
        std::shared_ptr<int> anchor = std::make_shared<int>(0);
        int reloads = 0;

        const std::string& Title() const override { return title; }
        Guid AssetGuid() const override { return guid; }
        bool Dirty() const override { return memory != saved; }
        bool Save() override { saved = disk = memory; return true; }
        void Draw(bool&) override {}
        void NoteMoved(const std::filesystem::path&) override {}
        ExternalReloadResult ReloadFromExternalChange() override
        {
            if (disk == saved && memory == saved) return ExternalReloadResult::Unchanged;   // our own save's echo
            memory = saved = disk;
            ++reloads;
            return ExternalReloadResult::Reloaded;
        }
        void ExpireHistory() override { anchor = std::make_shared<int>(0); }
        bool DiskDiffersFromSaved() const override { return disk != saved; }
    };

    std::unique_ptr<Astra::Registry> Reg()
    {
        return std::make_unique<Astra::Registry>(std::make_shared<Astra::ComponentRegistry>());
    }
}

TEST_CASE("external asset reload: clean -> reloaded, history pruned, inspector invalidated, note shown", "[text-astext]")
{
    auto reg = Reg();
    int stepsFreed = 0;                                      // outlives the stack (declared first)
    CommandStack stack([&reg]() -> Astra::Registry& { return *reg; });
    DocumentHost host;
    auto* doc = static_cast<FakeDoc*>(host.Add(std::make_unique<FakeDoc>()));
    stack.Push(std::make_unique<Step>(doc->anchor, &stepsFreed));
    doc->memory = "v2"; doc->Save();                         // an edit, saved: clean with one step
    REQUIRE(stack.CanUndo());

    int invalidated = 0;
    const ExternalReloadContext ctx{ &stack, [&](EditorDocument&) { ++invalidated; } };
    doc->disk = "v3";                                        // Open as Text saved new bytes
    CHECK(ApplyExternalAssetChange(host, doc->guid, ctx) == ExternalChangeOutcome::Reloaded);
    CHECK(doc->memory == "v3");
    CHECK_FALSE(stack.CanUndo());                            // the pre-reload step is gone...
    CHECK(stepsFreed == 1);                                  // ...REMOVED by PruneExpired, not merely skipped as expired
    CHECK(invalidated == 1);
    CHECK(doc->ExternalStrip().HistoryNoteShown());
    CHECK(ExternalChangeStrip::kHistoryClearedText == "History cleared: the file was changed outside this editor");
}

TEST_CASE("external asset reload: our own save's echo changes nothing", "[text-astext]")
{
    DocumentHost host;
    auto* doc = static_cast<FakeDoc*>(host.Add(std::make_unique<FakeDoc>()));
    const ExternalReloadContext ctx{ nullptr, {} };
    CHECK(ApplyExternalAssetChange(host, doc->guid, ctx) == ExternalChangeOutcome::Unchanged);
    CHECK_FALSE(doc->ExternalStrip().HistoryNoteShown());
}

TEST_CASE("external asset reload: save, then edit, then the poll sees the save -- no conflict, nothing lost (finding 6.2)", "[text-astext]")
{
    auto reg = Reg();
    CommandStack stack([&reg]() -> Astra::Registry& { return *reg; });
    DocumentHost host;
    auto* doc = static_cast<FakeDoc*>(host.Add(std::make_unique<FakeDoc>()));
    stack.Push(std::make_unique<Step>(doc->anchor));
    doc->memory = "v2"; doc->Save();                         // the save bumps the file's mtime...
    doc->memory = "v2 + typing after the save";              // ...and the user keeps editing before the 1 Hz poll
    REQUIRE(doc->Dirty());
    const ExternalReloadContext ctx{ &stack, {} };
    CHECK(ApplyExternalAssetChange(host, doc->guid, ctx) == ExternalChangeOutcome::Unchanged);
    CHECK_FALSE(doc->ExternalStrip().ConflictShown());       // the file is the document's own last save
    CHECK(doc->memory == "v2 + typing after the save");      // the post-save edits survive
    CHECK(stack.CanUndo());
    CHECK(doc->reloads == 0);

    doc->disk = "theirs";                                    // a REAL external change now
    CHECK(ApplyExternalAssetChange(host, doc->guid, ctx) == ExternalChangeOutcome::Conflict);
    CHECK(doc->ExternalStrip().ConflictShown());
}

TEST_CASE("external asset reload: dirty -> conflict banner; Reload discards mine and clears history", "[text-astext]")
{
    auto reg = Reg();
    int stepsFreed = 0;                                      // outlives the stack (declared first)
    CommandStack stack([&reg]() -> Astra::Registry& { return *reg; });
    DocumentHost host;
    auto* doc = static_cast<FakeDoc*>(host.Add(std::make_unique<FakeDoc>()));
    stack.Push(std::make_unique<Step>(doc->anchor, &stepsFreed));
    doc->memory = "mine";                                    // unsaved
    doc->disk = "theirs";
    const ExternalReloadContext ctx{ &stack, {} };
    CHECK(ApplyExternalAssetChange(host, doc->guid, ctx) == ExternalChangeOutcome::Conflict);
    CHECK(doc->memory == "mine");                            // nothing lost yet
    CHECK(doc->ExternalStrip().ConflictShown());
    CHECK(stack.CanUndo());
    CHECK(stepsFreed == 0);

    doc->ExternalStrip().ChooseReload();                     // the banner's Reload button
    CHECK(doc->memory == "theirs");
    CHECK_FALSE(stack.CanUndo());
    CHECK(stepsFreed == 1);                                  // removed by PruneExpired, not merely skipped
    CHECK_FALSE(doc->ExternalStrip().ConflictShown());
    CHECK(doc->ExternalStrip().HistoryNoteShown());
}

TEST_CASE("external asset reload: the origin document and unrelated guids are skipped", "[text-astext]")
{
    DocumentHost host;
    auto* doc = static_cast<FakeDoc*>(host.Add(std::make_unique<FakeDoc>()));
    doc->disk = "v9";
    const ExternalReloadContext ctx{ nullptr, {} };
    CHECK(ApplyExternalAssetChange(host, Guid::Generate(), ctx) == ExternalChangeOutcome::NoDocument);
    CHECK(ApplyExternalAssetChange(host, doc->guid, ctx, /*origin*/ doc) == ExternalChangeOutcome::NoDocument);
    CHECK(doc->reloads == 0);
}

TEST_CASE("disk snapshot: a capture matches its own bytes; any byte change, a missing file or no capture differs", "[text-astext]")
{
    // A directory unique to this run (parallel runs never share it), removed at the end.
    const auto dir = std::filesystem::temp_directory_path() / ("arcane-disk-snapshot-" + Guid::Generate().ToString());
    std::filesystem::create_directories(dir);
    const auto p = dir / "a.arcsprite";
    { std::ofstream(p, std::ios::binary) << "{ \"ppu\": 16 }\n"; }

    DiskSnapshot s;
    CHECK_FALSE(s.Valid());
    CHECK(s.FileDiffers(p));                                 // never captured: cannot tell -> differs
    s.Capture(p);
    REQUIRE(s.Valid());
    CHECK_FALSE(s.FileDiffers(p));
    { std::ofstream(p, std::ios::binary | std::ios::trunc) << "{ \"ppu\": 16 }\n"; }   // rewritten, same bytes (a touch)
    CHECK_FALSE(s.FileDiffers(p));
    { std::ofstream(p, std::ios::binary | std::ios::trunc) << "{ \"ppu\": 32 }\n"; }   // same size, other bytes
    CHECK(s.FileDiffers(p));
    std::filesystem::remove(p);
    CHECK(s.FileDiffers(p));                                 // unreadable: differs
    s.Capture(p);
    CHECK_FALSE(s.Valid());                                  // capturing a missing file leaves it invalid

    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
}

TEST_CASE("external change strip: a conflict clears a showing History-cleared note; Keep mine never brings it back", "[text-astext]")
{
    ExternalChangeStrip strip;
    strip.NoteHistoryCleared();                              // an earlier clean reload's note is still up
    REQUIRE(strip.HistoryNoteShown());
    int reloads = 0;
    strip.NoteConflict("a.arcsprite", [&] { ++reloads; });   // then a real conflict arrives
    CHECK(strip.ConflictShown());
    CHECK_FALSE(strip.HistoryNoteShown());                   // the stale note is gone with it
    strip.ChooseKeepMine();
    CHECK_FALSE(strip.ConflictShown());
    CHECK_FALSE(strip.HistoryNoteShown());                   // ...and does not reappear after Keep mine
    CHECK(reloads == 0);
}
