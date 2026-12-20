// Tests/ArcaneTests/src/Text/DedicatedReloadTest.cpp
// s5.4 audit fixes: each dedicated editor reloads under a clean working copy
// with its pre-reload undo steps gone; its own save's echo is Unchanged.
#include <catch2/catch_test_macros.hpp>

#include "Documents/DocumentHost.hpp"
#include "Documents/ExternalAssetReload.hpp"
#include "Documents/InputActionsDocument.hpp"
#include "Documents/MeshDocument.hpp"
#include "Documents/ShaderEditorDocument.hpp"
#include "Documents/SpriteDocument.hpp"

#include <Arcane/Edit/Command.hpp>
#include <Arcane/Edit/CommandStack.hpp>
#include <Arcane/Material/MaterialAsset.hpp>
#include <Arcane/Mesh/MeshAsset.hpp>
#include <Arcane/Sprite/SpriteAsset.hpp>
#include <Astra/Registry/Registry.hpp>

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <memory>

using namespace Arcane;
using namespace Arcane::Editor;

namespace
{
    std::filesystem::path Dir(const char* n)
    {
        const auto d = std::filesystem::temp_directory_path() / "arcane-dedicated-reload" / n;
        std::filesystem::remove_all(d);
        std::filesystem::create_directories(d);
        return d;
    }

    // The input-document tests' minimal valid .arcinput (InputActionsEditorModelTest.cpp's DocumentJson).
    constexpr const char* kInputV1 = R"JSON({
        "version":1,"id":"6a1d6a1d-6a1d-4a1d-8a1d-6a1d6a1d6a1d",
        "defaultMap":"22222222-2222-4222-8222-222222222222","controlSchemes":[],
        "actionMaps":[{"id":"22222222-2222-4222-8222-222222222222","name":"Player","actions":[
          {"id":"33333333-3333-4333-8333-333333333333","name":"Jump","type":"Button","bindings":[
            {"id":"44444444-4444-4444-8444-444444444444","path":"<Keyboard>/space"}]}
        ]}]
    })JSON";

    void WriteText(const std::filesystem::path& p, const std::string& text)
    {
        std::ofstream(p, std::ios::binary | std::ios::trunc) << text;
    }

    // Rename the first action through the model, as the widgets do (one undo step).
    void RenameFirstAction(InputActionsDocument& doc, const char* name)
    {
        nlohmann::json after = doc.Model().Draft();
        after["actionMaps"][0]["actions"][0]["name"] = name;
        REQUIRE(doc.Model().ApplyEdit("rename", doc.Model().Draft(), after));
    }
}

TEST_CASE("material document: clean reload drops every pre-reload step; own save echoes Unchanged", "[text-astext][material]")
{
    auto reg = std::make_unique<Astra::Registry>(std::make_shared<Astra::ComponentRegistry>());
    CommandStack stack([&reg]() -> Astra::Registry& { return *reg; });
    const auto dir = Dir("mat");
    MaterialAssetData data;
    data.id = Guid::Generate();
    data.name = "probe";
    data.kind = "Sprite";
    const auto path = dir / "probe.arcmat";
    REQUIRE(SaveMaterialAsset(path, data));

    // DocServices is the namespace-level Arcane::Editor::DocServices (not a
    // nested type); construction copied from ShaderEditorDocumentTest.cpp.
    DocServices services;
    services.undo = [p = &stack]() -> Arcane::CommandStack* { return p; };
    auto doc = std::make_unique<ShaderEditorDocument>(services, path, data);
    // One document step holding the document's real anchor, exactly as the
    // document's own ParamEditCommand/GraphEditCommand hold it (:207-283).
    struct AnchoredStep final : ICommand
    {
        std::weak_ptr<ShaderEditorDocument*> anchor;
        explicit AnchoredStep(std::weak_ptr<ShaderEditorDocument*> a) : anchor(std::move(a)) {}
        void Undo() override {}
        void Redo() override {}
        const char* Label() const override { return "param"; }
        bool AffectsScene() const override { return false; }
        bool IsExpired() const override { const auto d = anchor.lock(); return !d || !*d; }
    };
    stack.Push(std::make_unique<AnchoredStep>(doc->AnchorForTest()));
    REQUIRE(doc->Save());
    REQUIRE(stack.CanUndo());
    CHECK_FALSE(doc->DiskDiffersFromSaved());                                   // finding 6.2: the file is our last save
    CHECK(doc->ReloadFromExternalChange() == ExternalReloadResult::Unchanged);   // the file IS what we saved

    MaterialAssetData external = *LoadMaterialAsset(path);
    external.name = "edited outside";
    REQUIRE(SaveMaterialAsset(path, external));
    CHECK(doc->DiskDiffersFromSaved());
    const ExternalReloadContext ctx{ &stack, {} };
    CHECK(ReloadAndClearHistory(*doc, ctx) == ExternalReloadResult::Reloaded);
    CHECK(doc->Title() == "edited outside");
    CHECK_FALSE(stack.CanUndo());
    CHECK(doc->ExternalStrip().HistoryNoteShown());
    CHECK_FALSE(doc->DiskDiffersFromSaved());                                   // the reload re-captured the file
}

TEST_CASE("sprite document: clean reload replaces the data, republishes, drops history", "[text-astext][sprite]")
{
    auto reg = std::make_unique<Astra::Registry>(std::make_shared<Astra::ComponentRegistry>());
    CommandStack stack([&reg]() -> Astra::Registry& { return *reg; });
    const auto dir = Dir("sprite");
    const auto path = dir / "s.arcsprite";
    SpriteAssetData data = SpriteDocument::NewSpriteData(Guid::Generate(), "s");
    REQUIRE(SaveSpriteAsset(path, data));

    int republished = 0;
    SpriteDocument::Services sv;
    sv.undo = [&stack] { return &stack; };
    sv.invalidateSprite = [&](const Guid&) { ++republished; };
    SpriteDocument doc(sv, path, data);
    const SpriteAssetData before = doc.Data();
    SpriteAssetData edited = before;
    edited.ppu = 64.0f;
    doc.ApplySpriteData(edited);
    doc.PushDataEdit("ppu", before);
    REQUIRE(doc.Save());
    REQUIRE(stack.CanUndo());
    CHECK(doc.ReloadFromExternalChange() == ExternalReloadResult::Unchanged);

    SpriteAssetData outside = *LoadSpriteAsset(path);
    outside.ppu = 8.0f;
    REQUIRE(SaveSpriteAsset(path, outside));
    republished = 0;
    CHECK(ReloadAndClearHistory(doc, ExternalReloadContext{ &stack, {} }) == ExternalReloadResult::Reloaded);
    CHECK(doc.Data().ppu == 8.0f);
    CHECK_FALSE(doc.Dirty());
    CHECK(republished == 1);                                  // the viewport sees the reloaded sprite
    CHECK_FALSE(stack.CanUndo());
}

TEST_CASE("sprite document: save, edit, then the asset poll sees the save -- no conflict banner, the edits stay (finding 6.2)", "[text-astext][sprite]")
{
    auto reg = std::make_unique<Astra::Registry>(std::make_shared<Astra::ComponentRegistry>());
    CommandStack stack([&reg]() -> Astra::Registry& { return *reg; });
    const auto dir = Dir("sprite-echo");
    const auto path = dir / "s.arcsprite";
    SpriteAssetData data = SpriteDocument::NewSpriteData(Guid::Generate(), "s");
    REQUIRE(SaveSpriteAsset(path, data));

    SpriteDocument::Services sv;
    sv.undo = [&stack] { return &stack; };
    DocumentHost host;
    auto* doc = static_cast<SpriteDocument*>(host.Add(std::make_unique<SpriteDocument>(sv, path, data)));
    const ExternalReloadContext ctx{ &stack, {} };

    SpriteAssetData before = doc->Data();
    SpriteAssetData edited = before;
    edited.ppu = 64.0f;
    doc->ApplySpriteData(edited);
    doc->PushDataEdit("ppu", before);
    REQUIRE(doc->Save());                                     // the save moves the mtime PollAssetWatch reads
    before = doc->Data();
    edited = before;
    edited.ppu = 48.0f;                             // more typing before the 1 Hz poll runs
    doc->ApplySpriteData(edited);
    doc->PushDataEdit("ppu", before);
    REQUIRE(doc->Dirty());
    CHECK_FALSE(doc->DiskDiffersFromSaved());

    // What PollAssetWatch now does on the mtime change (TE6-11): no banner, nothing reloaded.
    CHECK(ApplyExternalAssetChange(host, doc->AssetGuid(), ctx) == ExternalChangeOutcome::Unchanged);
    CHECK_FALSE(doc->ExternalStrip().ConflictShown());
    CHECK(doc->Data().ppu == 48.0f);
    CHECK(doc->Dirty());

    SpriteAssetData outside = *LoadSpriteAsset(path);         // now a real external edit
    outside.ppu = 8.0f;
    REQUIRE(SaveSpriteAsset(path, outside));
    CHECK(doc->DiskDiffersFromSaved());
    CHECK(ApplyExternalAssetChange(host, doc->AssetGuid(), ctx) == ExternalChangeOutcome::Conflict);
    CHECK(doc->ExternalStrip().ConflictShown());
    CHECK(doc->Data().ppu == 48.0f);                // banner first; nothing lost
}

TEST_CASE("mesh document: clean reload replaces the data, rebuilds the preview, drops history", "[text-astext][mesh]")
{
    auto reg = std::make_unique<Astra::Registry>(std::make_shared<Astra::ComponentRegistry>());
    CommandStack stack([&reg]() -> Astra::Registry& { return *reg; });
    const auto dir = Dir("mesh");
    const auto path = dir / "m.arcmesh";
    MeshAssetData data;
    data.id = Guid::Generate();
    REQUIRE(SaveMeshAsset(path, data));

    int republished = 0;
    MeshDocument::Services sv;   // headless, as MeshDocumentTest.cpp: no chromeGraph/hostConfig -> no preview vehicle
    sv.undo = [&stack] { return &stack; };
    sv.invalidateMesh = [&](const Guid&) { ++republished; };
    MeshDocument doc(sv, path, data);
    const MeshAssetData before = doc.Data();
    MeshAssetData edited = before;
    MeshDocument::ClearPrimarySlotMaterial(edited);
    edited.name = "edited";
    doc.ApplyMeshData(edited);
    doc.PushDataEdit("rename", before);
    REQUIRE(doc.Save());
    REQUIRE(stack.CanUndo());
    CHECK_FALSE(doc.DiskDiffersFromSaved());                  // finding 6.2: the file is the document's own save
    CHECK(doc.ReloadFromExternalChange() == ExternalReloadResult::Unchanged);

    MeshAssetData outside = *LoadMeshAsset(path);
    outside.name = "outside";
    REQUIRE(SaveMeshAsset(path, outside));
    CHECK(doc.DiskDiffersFromSaved());
    republished = 0;
    const std::uint64_t previewDrops = doc.PreviewGeometryInvalidations();
    CHECK(ReloadAndClearHistory(doc, ExternalReloadContext{ &stack, {} }) == ExternalReloadResult::Reloaded);
    CHECK(doc.Data().name == "outside");
    CHECK(doc.Title() == "outside");                          // NoteMoved re-derived the title from the reloaded name
    CHECK(doc.PreviewGeometryInvalidations() == previewDrops + 1);   // the window's preview was rebuilt (RebuildPreviewMesh)
    CHECK(republished == 1);
    CHECK_FALSE(stack.CanUndo());
}

TEST_CASE("input-actions document: clean reload replaces draft and saved, drops history", "[text-astext][input-doc]")
{
    auto reg = std::make_unique<Astra::Registry>(std::make_shared<Astra::ComponentRegistry>());
    CommandStack stack([&reg]() -> Astra::Registry& { return *reg; });
    const auto dir = Dir("input");
    const auto path = dir / "p.arcinput";
    WriteText(path, kInputV1);
    auto doc = InputActionsDocument::Open(path, [&stack] { return &stack; });
    REQUIRE(doc);
    RenameFirstAction(*doc, "Leap");
    REQUIRE(doc->Save());
    REQUIRE(stack.CanUndo());
    CHECK_FALSE(doc->DiskDiffersFromSaved());                 // finding 6.2: the file is the document's own save
    CHECK(doc->ReloadFromExternalChange() == ExternalReloadResult::Unchanged);

    WriteText(path, kInputV1);                                // edited outside: back to "Jump"
    CHECK(doc->DiskDiffersFromSaved());
    CHECK(ReloadAndClearHistory(*doc, ExternalReloadContext{ &stack, {} }) == ExternalReloadResult::Reloaded);
    CHECK(doc->Model().Draft()["actionMaps"][0]["actions"][0]["name"] == "Jump");
    CHECK_FALSE(doc->Dirty());                                // draft AND saved became the file
    CHECK_FALSE(stack.CanUndo());
    CHECK(doc->ExternalStrip().HistoryNoteShown());
    CHECK_FALSE(doc->DiskDiffersFromSaved());                 // the reload re-captured the bytes
}

TEST_CASE("input-actions document: the asset poll after save-then-edit keeps the edits; a real change while dirty raises the banner", "[text-astext][input-doc]")
{
    auto reg = std::make_unique<Astra::Registry>(std::make_shared<Astra::ComponentRegistry>());
    CommandStack stack([&reg]() -> Astra::Registry& { return *reg; });
    const auto dir = Dir("input-dirty");
    const auto path = dir / "p.arcinput";
    WriteText(path, kInputV1);
    DocumentHost host;
    host.RegisterFactory(".arcinput", [&stack](const std::filesystem::path& p) -> std::unique_ptr<EditorDocument>
                         { return InputActionsDocument::Open(p, [&stack] { return &stack; }); });
    auto* doc = dynamic_cast<InputActionsDocument*>(host.OpenPath(path));
    REQUIRE(doc);
    const Guid guid = doc->AssetGuid();
    const ExternalReloadContext ctx{ &stack, {} };

    RenameFirstAction(*doc, "Leap");
    REQUIRE(doc->Save());
    RenameFirstAction(*doc, "Hop");                           // edited after the save: dirty
    REQUIRE(doc->Dirty());
    CHECK(ApplyExternalAssetChange(host, guid, ctx) == ExternalChangeOutcome::Unchanged);   // the save's own echo
    CHECK(doc->Model().Draft()["actionMaps"][0]["actions"][0]["name"] == "Hop");
    CHECK_FALSE(doc->ExternalStrip().ConflictShown());

    WriteText(path, kInputV1);                                // a real change under the dirty draft
    CHECK(ApplyExternalAssetChange(host, guid, ctx) == ExternalChangeOutcome::Conflict);
    CHECK(doc->ExternalStrip().ConflictShown());
    CHECK(doc->Model().Draft()["actionMaps"][0]["actions"][0]["name"] == "Hop");   // nothing lost
    CHECK(stack.CanUndo());
}
