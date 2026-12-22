// Tests/ArcaneTests/src/Text/OpenAsTextTest.cpp
// s11.4: "Open as Text read-only -> unlock -> save -> asset reload, with the
// dedicated editor clean (history cleared, note shown) and dirty (conflict
// banner)". In-process: a real DocumentHost holding a real SpriteDocument and
// a real TextDocument over the same .arcsprite. The app's glue IS
// OpenAsTextFlow (EditorApp::OpenAsText wraps it), and the fixture's afterSave
// comes from ComposeTextAfterSave, the very function EditorApp calls (D-R7,
// CANON B21) -- the test never builds its own chain. Review Focus F4: a
// grammar opened as text keeps BOTH after-save behaviours.
#include <catch2/catch_test_macros.hpp>

#include "Documents/DocumentHost.hpp"
#include "Documents/ExternalAssetReload.hpp"
#include "Documents/SpriteDocument.hpp"
#include <Arcane/Text/Core/TextCommands.hpp>
#include "TextEditor/Document/OpenAsText.hpp"
#include "TextEditor/Document/TextDocument.hpp"
#include "TextEditor/Document/TextFileIO.hpp"
#include <Arcane/Text/Syntax/HighlightWorker.hpp>
#include "TextEditor/View/TextModel.hpp"
#include "TextEditor/View/TextSyntaxService.hpp"

#include <Arcane/Edit/CommandStack.hpp>
#include <Arcane/Project/AssetRegistry.hpp>
#include <Arcane/Sprite/SpriteAsset.hpp>
#include <Astra/Registry/Registry.hpp>

#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>
#include <vector>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <Windows.h>   // GetShortPathNameW (the 8.3 leg)
#endif

using namespace Arcane;
using namespace Arcane::Editor;

namespace
{
    std::filesystem::path FreshDir(const char* name)
    {
        const auto dir = std::filesystem::temp_directory_path() / "arcane-open-as-text" / name;
        std::filesystem::remove_all(dir);
        std::filesystem::create_directories(dir);
        return dir;
    }

    void WriteFile(const std::filesystem::path& p, std::string_view text)
    {
        std::filesystem::create_directories(p.parent_path());
        std::ofstream out(p, std::ios::binary | std::ios::trunc);
        out << text;
    }

    // Replace the whole text in ONE transaction, through TE1's command class
    // (product code never calls TextBuffer::BeginTransaction/Edit/EndTransaction).
    void ReplaceAll(TextDocument& t, std::string text)
    {
        const Text::ByteOffset size = t.Buffer().Text().Size();
        Text::TextCommands(t.Buffer(), t.Model().selections, DefaultEditContext(t.Model()))
            .EditAndMap(Text::TransactionKind::Other, { Text::EditOp{ Text::ByteRange{ 0, size }, std::move(text) } },
                        Text::Bias::Left, Text::Bias::Left, Text::Bias::Right);
    }

    struct Fixture
    {
        std::unique_ptr<Astra::Registry> reg = std::make_unique<Astra::Registry>(std::make_shared<Astra::ComponentRegistry>());
        CommandStack stack{ [this]() -> Astra::Registry& { return *reg; } };
        DocumentHost host;
        std::filesystem::path path;
        SpriteDocument* sprite = nullptr;
        TextDocumentServices services;
        int assetSaves = 0;   // the app's afterAssetSave (cache invalidation) stand-in

        explicit Fixture(const char* name, bool openDedicated = true)
        {
            path = FreshDir(name) / "s.arcsprite";
            SpriteAssetData data = SpriteDocument::NewSpriteData(Guid::Generate(), "s");
            REQUIRE(SaveSpriteAsset(path, data));
            host.RegisterFactory(".arcsprite", [this](const std::filesystem::path& p) -> std::unique_ptr<EditorDocument> {
                SpriteDocument::Services sv; sv.undo = [this] { return &stack; };
                return std::make_unique<SpriteDocument>(sv, p, *LoadSpriteAsset(p)); });
            if (openDedicated)
            {
                sprite = static_cast<SpriteDocument*>(host.OpenPath(path));
                REQUIRE(sprite);
            }
            // The app's services (TE2-20 wiring): the asset id from the file,
            // and afterSave from THE composition (D-R7) -- no syntax service here.
            services.peekGuid = [](const std::filesystem::path& p) { return AssetRegistry::PeekId(p).value_or(Guid::Nil()); };
            Compose(nullptr);
        }

        // Exactly what EditorApp does in TE2-20's route block, with the
        // fixture's history and cache-invalidation stand-in.
        void Compose(TextSyntaxService* syntax)
        {
            ComposeTextAfterSave(TextAfterSaveLinks{ syntax,
                                                     [this] { return ExternalReloadContext{ &stack, {} }; },
                                                     [this](const std::filesystem::path&) { ++assetSaves; } },
                                 host, services);
        }

        OpenAsTextFlow Flow()
        {
            return OpenAsTextFlow{ host, ExternalReloadContext{ &stack, {} },
                                   [this](const std::filesystem::path&) { ++assetSaves; }, services };
        }

        void EditSprite()
        {
            const SpriteAssetData before = sprite->Data();
            SpriteAssetData edited = before;
            edited.ppu = 33.0f;
            sprite->ApplySpriteData(edited);
            sprite->PushDataEdit("ppu", before);
        }
    };

    constexpr std::string_view kGrammar = R"({"format":"arcsyntax","version":1,"name":"Test","scope":"source.t","files":[".tst"],
        "patterns":[{"match":"//.*$","scope":"comment.line.t"},{"match":"[0-9]+","scope":"constant.numeric.t"}]})";
}

TEST_CASE("open as text: an asset with a dedicated editor opens locked; Enable editing unlocks", "[text-astext][witness][text]")
{
    Fixture f("locked");
    OpenAsTextFlow flow = f.Flow();
    TextDocument* t = flow.Open(f.path);
    REQUIRE(t);
    CHECK(flow.lastError.empty());
    CHECK(t->LockedByDedicatedEditor());
    CHECK(t->ReadOnly());
    CHECK(t->ReadOnlyReason() == TextReadOnlyReason::Locked);
    CHECK(t->Banner().kind == TextBannerKind::Locked);
    CHECK(t->Banner().message == "'s.arcsprite' has its own editor. This view is read-only.");
    CHECK(BannerActions(t->Banner()) == std::vector<TextBannerAction>{ TextBannerAction::EnableEditing });
    CHECK(std::string_view(BannerActionLabel(TextBannerAction::EnableEditing)) == "Enable editing");
    CHECK_FALSE(t->Save());                                      // locked: nothing is written

    CHECK(t->EnableEditing());
    CHECK_FALSE(t->LockedByDedicatedEditor());
    CHECK_FALSE(t->ReadOnly());
    CHECK(t->Banner().kind == TextBannerKind::None);
    CHECK(f.Flow().Open(f.path) == t);                           // one tab per canonical path
    CHECK(f.host.Count() == 2u);                                 // the sprite editor + one text tab

    OpenAsTextFlow missing = f.Flow();
    CHECK(missing.Open(f.path.parent_path() / "missing.txt") == nullptr);
    CHECK_FALSE(missing.lastError.empty());                      // TE2-15's error text, for the caller to show
}

TEST_CASE("open as text: another spelling of an open file finds its one tab (canonical lookup first)", "[text-astext][witness][text]")
{
    // Spec s5.3: any spelling of an open file is its one tab. Open canonicalises
    // the RAW path (TE2-5's CanonicalFilePath) BEFORE FindByCanonicalPath, so a
    // differently-cased or `..`-containing spelling must not open a second tab.
    Fixture f("spelling");
    TextDocument* t = f.Flow().Open(f.path);
    REQUIRE(t);
    REQUIRE(f.host.Count() == 2u);                               // the sprite editor + one text tab

    const std::filesystem::path dir = f.path.parent_path();
    const std::filesystem::path dotted = dir / ".." / dir.filename() / "s.arcsprite";
    REQUIRE(dotted != f.path);

    OpenAsTextFlow viaDots = f.Flow();
    CHECK(viaDots.Open(dotted) == t);
    CHECK(viaDots.lastError.empty());
    CHECK(f.host.Count() == 2u);                                 // still one text tab
    CHECK(t->LockedByDedicatedEditor());                         // the reopen left the lock alone

#ifdef _WIN32
    // Windows-only legs (R3-10): NTFS is case-insensitive and has 8.3 names.
    const std::filesystem::path upper = dir / "S.ARCSPRITE";
    REQUIRE(upper != f.path);
    OpenAsTextFlow viaCase = f.Flow();
    CHECK(viaCase.Open(upper) == t);
    CHECK(viaCase.lastError.empty());
    CHECK(f.host.Count() == 2u);

    // s11.4 "a different-case / 8.3 path focuses a single tab" (finding 6.16):
    // the real file's short name, end to end through the flow and the host.
    std::wstring shortName(MAX_PATH, L'\0');
    const DWORD n = ::GetShortPathNameW(f.path.c_str(), shortName.data(), static_cast<DWORD>(shortName.size()));
    shortName.resize(n);
    if (n == 0 || std::filesystem::path(shortName) == f.path)
    {
        WARN("8.3 names are disabled on this volume -- the short-name leg did not run (TE2-5's [text-io] case records the same)");
        return;
    }
    OpenAsTextFlow viaShort = f.Flow();
    CHECK(viaShort.Open(std::filesystem::path(shortName)) == t);
    CHECK(viaShort.lastError.empty());
    CHECK(f.host.Count() == 2u);
#endif
}

TEST_CASE("open as text: save under a CLEAN dedicated editor reloads it, clears its history, shows the note", "[text-astext][witness][text]")
{
    Fixture f("clean");
    f.EditSprite();
    REQUIRE(f.sprite->Save());                                   // clean, one undo step
    REQUIRE(f.stack.CanUndo());

    TextDocument* t = f.Flow().Open(f.path);
    REQUIRE(t);
    REQUIRE(t->EnableEditing());
    std::string text = t->Buffer().Text().ToString();
    // Search AFTER the "ppu" key: the id and texture guids are hex and may contain "33" (rev-3 re-vet).
    const auto at = text.find("33", text.find("\"ppu\""));
    REQUIRE(at != std::string::npos);
    text.replace(at, 2, "77");
    ReplaceAll(*t, text);
    REQUIRE(t->Save());

    CHECK(f.sprite->Data().ppu == 77.0f);
    CHECK_FALSE(f.stack.CanUndo());
    CHECK(f.sprite->ExternalStrip().HistoryNoteShown());
    CHECK(f.assetSaves == 1);                                    // the app's cache invalidation ran once
}

TEST_CASE("open as text: save under a DIRTY dedicated editor raises its conflict banner, losing nothing", "[text-astext][witness][text]")
{
    Fixture f("dirty");
    f.EditSprite();                                              // unsaved: ppu 33 in memory only
    TextDocument* t = f.Flow().Open(f.path);
    REQUIRE(t);
    REQUIRE(t->EnableEditing());
    std::string text = t->Buffer().Text().ToString();
    text += "\n";                                                // any byte change
    ReplaceAll(*t, text);
    REQUIRE(t->Save());

    CHECK(f.sprite->Data().ppu == 33.0f);              // the editor's unsaved value survives
    CHECK(f.sprite->ExternalStrip().ConflictShown());
    CHECK(f.stack.CanUndo());
}

TEST_CASE("open as text: a grammar saved as text reloads the grammar AND runs the asset path (F4)", "[text-astext][witness][text]")
{
    Fixture f("grammar");
    // The grammar lives in the service's engine search dir. Both sides use the
    // CANONICAL spelling: TEMP can be an 8.3 path, and NotifySaved matches the
    // saved document's canonical path against the search dirs.
    const auto written = f.path.parent_path() / "engine" / "Test.arcsyntax";
    WriteFile(written, kGrammar);
    const std::filesystem::path grammar = CanonicalFilePath(written).value_or(written);
    TextSyntaxService svc(std::make_unique<Text::ManualHighlightExecutor>(), grammar.parent_path());
    const std::uint64_t gen = svc.Registry().Generation();

    // .arcsyntax is a TEXT route in the app (TE2-15's ExplicitTextExtensions),
    // so HasFactory is true; it has no dedicated editor, so it opens unlocked.
    f.host.RegisterTextFactory(".arcsyntax", [](const std::filesystem::path&) -> std::unique_ptr<EditorDocument> { return nullptr; });
    REQUIRE(f.host.HasFactory(grammar));
    REQUIRE_FALSE(f.host.HasDedicatedFactory(grammar));

    // The app's composition (D-R7): the SAME function EditorApp calls, now
    // with a syntax service -- TE3-30's NotifySaved link, then TE6-12's
    // AfterSave. Nothing here assigns afterSave by hand.
    const Guid assetId = Guid::Generate();
    f.services.peekGuid = [assetId](const std::filesystem::path&) { return assetId; };   // the asset path runs
    f.Compose(&svc);

    TextDocument* t = f.Flow().Open(grammar);
    REQUIRE(t);
    CHECK_FALSE(t->LockedByDedicatedEditor());
    CHECK_FALSE(t->ReadOnly());
    CHECK(t->AssetGuid() == assetId);
    std::string text = t->Buffer().Text().ToString();
    const auto at = text.find("comment.line.t");
    REQUIRE(at != std::string::npos);
    text.replace(at, std::string_view("comment.line.t").size(), "comment.block.t");
    ReplaceAll(*t, text);
    REQUIRE(t->Save());

    CHECK(svc.Registry().Generation() > gen);                    // the grammar reloaded live (TE3-30)
    CHECK(f.assetSaves == 1);                                    // AND the asset path ran (TE6-12)
}

// Review finding 2: the reverse order. "Open as text" first, then open the
// asset: the text tab carries the file's canonical path AND the asset guid, so
// OpenPath used to hand it back and the dedicated editor never opened.
TEST_CASE("open as text: opening the asset AFTER its text tab builds the dedicated editor (both stay open)", "[text-astext][text]")
{
    Fixture f("reverse", /*openDedicated*/ false);
    TextDocument* t = f.Flow().Open(f.path);
    REQUIRE(t);
    REQUIRE(f.host.Count() == 1u);

    EditorDocument* opened = f.host.OpenPath(f.path);
    REQUIRE(opened);
    CHECK(dynamic_cast<SpriteDocument*>(opened) != nullptr);     // the sprite editor, not the text tab
    CHECK(f.host.Count() == 2u);

    CHECK(f.host.OpenPath(f.path) == opened);                    // reopening focuses the sprite editor, not a third tab
    CHECK(f.host.Count() == 2u);
    CHECK(f.Flow().Open(f.path) == t);                           // and Open as Text still finds the text tab
    CHECK(f.host.Count() == 2u);
}

// Review finding 1: a scene has a dedicated editor that is not a DocumentHost
// factory, yet it must open as text locked like every other asset with its own editor.
TEST_CASE("open as text: a scene opens locked although the scene editor is not a document factory", "[text-astext][text]")
{
    Fixture f("scene", /*openDedicated*/ false);
    const std::filesystem::path scene = f.path.parent_path() / "level.arcscene";
    WriteFile(scene, "{\"version\":1,\"entities\":[]}");
    CHECK(f.host.HasDedicatedFactory(scene));
    OpenAsTextFlow flow = f.Flow();
    TextDocument* t = flow.Open(scene);
    REQUIRE(t);
    CHECK(t->LockedByDedicatedEditor());
    CHECK(t->ReadOnly());
    CHECK(t->Banner().kind == TextBannerKind::Locked);
}
