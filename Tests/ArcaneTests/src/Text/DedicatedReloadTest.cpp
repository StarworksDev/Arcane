// Tests/ArcaneTests/src/Text/DedicatedReloadTest.cpp
// s5.4 audit fixes: each dedicated editor reloads under a clean working copy
// with its pre-reload undo steps gone; its own save's echo is Unchanged.
#include <catch2/catch_test_macros.hpp>

#include "Documents/DocumentHost.hpp"
#include "Documents/ExternalAssetReload.hpp"
#include "Documents/ShaderEditorDocument.hpp"

#include <Arcane/Edit/Command.hpp>
#include <Arcane/Edit/CommandStack.hpp>
#include <Arcane/Material/MaterialAsset.hpp>
#include <Astra/Registry/Registry.hpp>

#include <filesystem>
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
