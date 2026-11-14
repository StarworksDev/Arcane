// Text editor TE2-19 (spec s5.3, s9): DocumentHost's canonical-path index, the
// fallback factory and OpenAt -- with fake documents -- and TextDocument::GoTo
// (CANON B8) on a real document.
#include <catch2/catch_test_macros.hpp>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

#include <Arcane/Text/Core/TextCommands.hpp>
#include "Documents/DocumentHost.hpp"
#include "TextEditor/Document/TextDocument.hpp"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <optional>
#include <string>
#include <vector>

using namespace Arcane::Editor;

namespace
{
    // The fake canonicalizer: lowercase, forward slashes.
    std::filesystem::path Lower(const std::filesystem::path& p)
    {
        std::string s = p.generic_string();
        std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        return s;
    }

    struct FakeTextDoc final : EditorDocument
    {
        std::string title;
        std::filesystem::path canonical;
        Arcane::Guid guid;
        int reopened = 0;
        std::vector<std::pair<std::uint32_t, std::uint32_t>> revealed;
        FakeTextDoc(const std::filesystem::path& p, Arcane::Guid g = Arcane::Guid::Nil())
            : title(p.filename().string()), canonical(Lower(p)), guid(g) {}
        const std::string& Title() const override { return title; }
        Arcane::Guid AssetGuid() const override { return guid; }
        bool Dirty() const override { return false; }
        bool Save() override { return true; }
        void Draw(bool&) override {}
        void NoteReopened() override { ++reopened; }
        void NoteMoved(const std::filesystem::path& p) override { title = p.filename().string(); canonical = Lower(p); }
        std::filesystem::path CanonicalPath() const override { return canonical; }
        void RevealPoint(std::uint32_t row, std::uint32_t col) override { revealed.emplace_back(row, col); }
    };

    struct Rig
    {
        DocumentHost host;
        int fallbackBuilds = 0;
        Rig()
        {
            host.SetPathCanonicalizer(&Lower);
            host.RegisterFactory(".arcmat", [](const std::filesystem::path& p) { return std::make_unique<FakeTextDoc>(p); });
            host.SetFallbackFactory(
                [this](const std::filesystem::path& p) -> std::unique_ptr<EditorDocument>
                {
                    ++fallbackBuilds;
                    return std::make_unique<FakeTextDoc>(p);
                },
                // The fake claims predicate: everything but a PNG and a C++ source
                // (the real one, TE2-20, refuses C/C++ until TE7-9 -- D15).
                [](const std::filesystem::path& p) { return p.extension() != ".png" && p.extension() != ".cpp"; });
        }
    };
}

TEST_CASE("document host: any spelling of an open file focuses its one tab", "[text-doc][editor]")
{
    Rig r;
    EditorDocument* a = r.host.OpenPath("C:/Proj/Config/Notes.MD");
    REQUIRE(a != nullptr);
    EditorDocument* b = r.host.OpenPath("c:/proj/config/notes.md");
    CHECK(b == a);
    CHECK(r.host.Count() == 1u);
    CHECK(r.fallbackBuilds == 1);                          // resolved by key BEFORE constructing a second document
    CHECK(static_cast<FakeTextDoc*>(a)->reopened == 1);
    CHECK(r.host.FindByCanonicalPath(Lower("C:/PROJ/config/NOTES.md")) == a);
}

TEST_CASE("document host: extension routes first, then the fallback when it claims the path", "[text-doc][editor]")
{
    Rig r;
    CHECK(r.host.OpenPath("C:/p/m.arcmat") != nullptr);
    CHECK(r.fallbackBuilds == 0);
    CHECK(r.host.OpenPath("C:/p/readme") != nullptr);       // no extension: the fallback
    CHECK(r.fallbackBuilds == 1);
    CHECK(r.host.OpenPath("C:/p/hero.png") == nullptr);     // not claimed
    CHECK(r.host.HasFactory("C:/p/a.txt"));
    CHECK(r.host.HasFactory("C:/p/m.arcmat"));
    CHECK_FALSE(r.host.HasFactory("C:/p/hero.png"));
    CHECK_FALSE(r.host.HasFactory("C:/p/a.cpp"));
}

TEST_CASE("document host: a path nothing claims opens nothing -- OpenPath and OpenAt alike", "[text-doc][editor]")
{
    Rig r;
    CHECK(r.host.OpenPath("C:/p/Game.cpp") == nullptr);
    CHECK(r.host.OpenAt(std::filesystem::path("C:/p/Game.cpp"), Arcane::Text::Point{ 41, 0 }) == nullptr);
    CHECK(r.fallbackBuilds == 0);                          // refused by `claims`, before anything is constructed
    CHECK(r.host.Count() == 0u);
}

TEST_CASE("document host: OpenAt opens or focuses and moves the cursor; OpenAt(guid) resolves first", "[text-doc][editor]")
{
    Rig r;
    EditorDocument* d = r.host.OpenAt(std::filesystem::path("C:/p/log.txt"), Arcane::Text::Point{ 9, 4 });
    REQUIRE(d != nullptr);
    EditorDocument* again = r.host.OpenAt(std::filesystem::path("C:/P/LOG.txt"), Arcane::Text::Point{ 2, 0 });
    CHECK(again == d);
    const auto& revealed = static_cast<FakeTextDoc*>(d)->revealed;
    REQUIRE(revealed.size() == 2u);
    CHECK(revealed[0] == std::pair<std::uint32_t, std::uint32_t>{ 9, 4 });
    CHECK(revealed[1] == std::pair<std::uint32_t, std::uint32_t>{ 2, 0 });

    const Arcane::Guid id = Arcane::Guid::Generate();
    CHECK(r.host.OpenAt(id, Arcane::Text::Point{}) == nullptr);   // no resolver yet
    r.host.SetGuidResolver([&](const Arcane::Guid& g) -> std::optional<std::filesystem::path>
    { return g == id ? std::optional<std::filesystem::path>("C:/p/log.txt") : std::nullopt; });
    CHECK(r.host.OpenAt(id, Arcane::Text::Point{ 1, 1 }) == d);
}

TEST_CASE("document host: a move or a Save As re-keys; closing drops the key", "[text-doc][editor]")
{
    Rig r;
    const Arcane::Guid id = Arcane::Guid::Generate();
    auto* doc = static_cast<FakeTextDoc*>(r.host.Add(std::make_unique<FakeTextDoc>("C:/p/old.json", id)));
    CHECK(r.host.FindByCanonicalPath(Lower("C:/p/old.json")) == doc);
    r.host.NoteAssetMoved(id, "C:/p/sub/new.json");
    CHECK(r.host.FindByCanonicalPath(Lower("C:/p/old.json")) == nullptr);
    CHECK(r.host.FindByCanonicalPath(Lower("C:/p/sub/new.json")) == doc);

    doc->canonical = Lower("C:/p/saved-as.json");           // the document changed its own identity (Save As)
    r.host.RefreshCanonicalKey(*doc);
    CHECK(r.host.FindByCanonicalPath(Lower("C:/p/sub/new.json")) == nullptr);
    CHECK(r.host.OpenPath("C:/P/SAVED-AS.json") == doc);

    r.host.RequestClose(doc);
    CHECK(r.host.Count() == 0u);
    CHECK(r.host.FindByCanonicalPath(Lower("C:/p/saved-as.json")) == nullptr);
}

// After TE2-20 HasFactory is true for every text file; HasDedicatedFactory is the
// "a dedicated editor takes it" fact (TE6-12's Open as Text lock, TE7-9's FileOpener).
TEST_CASE("document host: dedicated factories are told apart from text routes and the fallback", "[text-doc][editor]")
{
    DocumentHost host;
    const auto none = [](const std::filesystem::path&) -> std::unique_ptr<EditorDocument> { return nullptr; };
    host.RegisterFactory(".arcsprite", none);
    host.RegisterTextFactory(".md", none);
    host.SetFallbackFactory(none, [](const std::filesystem::path& p) { return p.extension() == ".cfgx"; });
    CHECK(host.HasDedicatedFactory("C:/p/s.ARCSPRITE"));                // case-insensitive, like HasFactory
    CHECK(host.HasFactory("C:/p/notes.md"));
    CHECK_FALSE(host.HasDedicatedFactory("C:/p/notes.md"));             // a text route is not a dedicated editor
    CHECK_FALSE(host.HasDedicatedFactory("C:/p/NOTES.MD"));
    CHECK(host.HasFactory("C:/p/a.cfgx"));
    CHECK_FALSE(host.HasDedicatedFactory("C:/p/a.cfgx"));               // nor is the fallback
    CHECK_FALSE(host.HasDedicatedFactory("C:/p/a.png"));                // nor nothing

    // A text route opens like any extension route.
    int textBuilds = 0;
    host.RegisterTextFactory(".TXT", [&](const std::filesystem::path& p) -> std::unique_ptr<EditorDocument>
    { ++textBuilds; return std::make_unique<FakeTextDoc>(p); });
    CHECK(host.OpenPath("C:/p/readme.txt") != nullptr);               // the registered spelling is lowered
    CHECK(textBuilds == 1);
    CHECK_FALSE(host.HasDedicatedFactory("C:/p/readme.txt"));
}

// CANON B8: GoTo is the one go-to-point; RevealPoint (DocumentHost::OpenAt's hook) forwards to it.
TEST_CASE("text document: GoTo clamps to the buffer and leaves one cursor there; RevealPoint forwards to it", "[text-doc][editor]")
{
    const std::filesystem::path p = std::filesystem::temp_directory_path() / "arcane-te2-goto.txt";
    std::ofstream(p, std::ios::binary) << "alpha\nbe\ngamma\n";   // rows start at 0, 6, 9, 15 (the empty last row)
    {
        std::string error;
        std::unique_ptr<TextDocument> doc = TextDocument::Open(p, {}, error);
        INFO(error);
        REQUIRE(doc != nullptr);
        TextModel& model = doc->Model();

        // Two cursors first: GoTo collapses them into one.
        Arcane::Text::TextCommands(model.buffer, model.selections, DefaultEditContext(model))
            .SetSelections({ Arcane::Text::Selection{ 0, 1, 1, std::nullopt }, Arcane::Text::Selection{ 0, 7, 7, std::nullopt } });
        REQUIRE(model.selections.Size() == 2u);

        doc->GoTo(Arcane::Text::Point{ 1, 1 });
        CHECK(model.selections.Size() == 1u);
        CHECK(model.selections.Primary().anchor == 7u);
        CHECK(model.selections.Primary().head == 7u);

        doc->GoTo(Arcane::Text::Point{ 1, 40 });               // the column clamps to the row's byte length ("be")
        CHECK(model.selections.Primary().head == 8u);

        doc->GoTo(Arcane::Text::Point{ 99, 3 });               // the row clamps to the last row (empty: column 0)
        CHECK(model.selections.Size() == 1u);
        CHECK(model.selections.Primary().head == 15u);
        CHECK(model.selections.Primary().anchor == 15u);

        doc->RevealPoint(2, 2);                                // the EditorDocument hook lands where GoTo does
        CHECK(model.selections.Primary().head == 11u);
        CHECK_FALSE(doc->Dirty());                             // moving the cursor is not an edit
    }
    std::filesystem::remove(p);
}

#if defined(_WIN32)   // the read-only Save As target is set through the Win32 attribute

// Carry (TE2-16/17): a move resets the whole settle state and the pending Save As route.
// The re-key goes DocumentHost::NoteAssetMoved -> EditorDocument::NoteMoved (TextDocument's
// override resets both) -> RefreshCanonicalKey.
TEST_CASE("text document: a DocumentHost re-key drops the pending replacement and the failed Save As route", "[text-doc][editor]")
{
    const std::filesystem::path dir = std::filesystem::temp_directory_path() / "arcane-te2-19-rekey";
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
    std::filesystem::create_directories(dir);
    const std::filesystem::path a = dir / "a.txt";
    const std::filesystem::path b = dir / "b.txt";
    const std::filesystem::path ro = dir / "ro.txt";
    std::ofstream(a, std::ios::binary) << "a\n";
    std::ofstream(ro, std::ios::binary) << "ro\n";
    REQUIRE(::SetFileAttributesW(ro.c_str(), FILE_ATTRIBUTE_READONLY));
    struct Cleanup
    {
        std::filesystem::path dir, ro;
        ~Cleanup()
        {
            ::SetFileAttributesW(ro.c_str(), FILE_ATTRIBUTE_NORMAL);
            std::error_code e;
            std::filesystem::remove_all(dir, e);
        }
    } const cleanup{ dir, ro };

    const Arcane::Guid id = Arcane::Guid::Generate();
    std::filesystem::path asked;
    TextDocumentServices services;
    services.peekGuid = [&](const std::filesystem::path&) { return id; };
    services.readOnlyReason = [&](const std::filesystem::path& f) { asked = f; return std::string("locked"); };
    std::string error;
    std::unique_ptr<TextDocument> owned = TextDocument::Open(a, services, error);
    INFO(error);
    REQUIRE(owned != nullptr);
    TextDocument* doc = owned.get();

    DocumentHost host;
    host.SetPathCanonicalizer([](const std::filesystem::path& p) { return CanonicalFilePath(p).value_or(p); });
    host.Add(std::move(owned));
    const std::filesystem::path oldKey = doc->CanonicalPath();
    REQUIRE(host.FindByCanonicalPath(oldKey) == doc);

    // A failed Save As leaves its banner pointing at ro.txt.
    CHECK_FALSE(doc->SaveAs(ro));
    REQUIRE(doc->Banner().kind == TextBannerKind::SaveReadOnly);
    REQUIRE(asked == *CanonicalFilePath(ro));

    // A replacement is seen once (not yet settled).
    std::ofstream(a, std::ios::binary) << "changed on disk\n";
    doc->PollDisk();
    CHECK(doc->Buffer().Text().ToString() == "a\n");

    // The file moves (same bytes, so the same stamp) and the host re-keys the open document.
    std::filesystem::rename(a, b);
    host.NoteAssetMoved(id, b);
    CHECK(host.FindByCanonicalPath(oldKey) == nullptr);
    CHECK(doc->CanonicalPath() == *CanonicalFilePath(b));
    CHECK(host.FindByCanonicalPath(doc->CanonicalPath()) == doc);
    CHECK(host.OpenPath(b) == doc);                       // any spelling of the new path focuses the one tab

    // The failed Save As's banner went with its route: nothing on screen names the old target.
    CHECK(doc->Banner().kind == TextBannerKind::None);

    // The next poll of the new path is a FIRST sighting: the old path's pending state is gone.
    doc->PollDisk();
    CHECK(doc->Buffer().Text().ToString() == "a\n");

    // The second poll of the new path settles the replacement.
    doc->PollDisk();
    CHECK(doc->Buffer().Text().ToString() == "changed on disk\n");

    std::ifstream in(ro, std::ios::binary);
    std::string roBytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    CHECK(roBytes == "ro\n");                              // the failed Save As target was never written
    CHECK((::GetFileAttributesW(ro.c_str()) & FILE_ATTRIBUTE_READONLY) != 0);
}

// Review I1: a move clears the failed Save As's banner with its route, so a button of the
// confirming "remove read-only and save" step cannot act on the document's own file.
TEST_CASE("text document: a re-key during the remove-read-only confirmation leaves every file alone", "[text-doc][editor]")
{
    const std::filesystem::path dir = std::filesystem::temp_directory_path() / "arcane-te2-19-rekey-confirm";
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
    std::filesystem::create_directories(dir);
    const std::filesystem::path a = dir / "a.txt";
    const std::filesystem::path b = dir / "b.txt";
    const std::filesystem::path ro = dir / "ro.txt";
    std::ofstream(a, std::ios::binary) << "a\n";
    std::ofstream(ro, std::ios::binary) << "ro\n";
    REQUIRE(::SetFileAttributesW(ro.c_str(), FILE_ATTRIBUTE_READONLY));
    REQUIRE(::SetFileAttributesW(a.c_str(), FILE_ATTRIBUTE_READONLY));   // the moved file: a stray save would fail or change it
    struct Cleanup
    {
        std::filesystem::path dir, a, b, ro;
        ~Cleanup()
        {
            ::SetFileAttributesW(ro.c_str(), FILE_ATTRIBUTE_NORMAL);
            ::SetFileAttributesW(a.c_str(), FILE_ATTRIBUTE_NORMAL);
            ::SetFileAttributesW(b.c_str(), FILE_ATTRIBUTE_NORMAL);
            std::error_code e;
            std::filesystem::remove_all(dir, e);
        }
    } const cleanup{ dir, a, b, ro };

    const Arcane::Guid id = Arcane::Guid::Generate();
    TextDocumentServices services;
    services.peekGuid = [&](const std::filesystem::path&) { return id; };
    services.readOnlyReason = [](const std::filesystem::path&) { return std::string("locked"); };
    std::string error;
    std::unique_ptr<TextDocument> owned = TextDocument::Open(a, services, error);
    INFO(error);
    REQUIRE(owned != nullptr);
    TextDocument* doc = owned.get();
    DocumentHost host;
    host.SetPathCanonicalizer([](const std::filesystem::path& p) { return CanonicalFilePath(p).value_or(p); });
    host.Add(std::move(owned));

    CHECK_FALSE(doc->SaveAs(ro));
    REQUIRE(doc->Banner().kind == TextBannerKind::SaveReadOnly);
    doc->ApplyBannerAction(TextBannerAction::RemoveReadOnlyAndSave);
    REQUIRE(doc->Banner().confirmingRemoveReadOnly);

    std::filesystem::rename(a, b);
    host.NoteAssetMoved(id, b);
    CHECK(doc->Banner().kind == TextBannerKind::None);
    doc->ApplyBannerAction(TextBannerAction::ConfirmRemoveReadOnly);
    doc->ApplyBannerAction(TextBannerAction::Retry);

    const auto slurp = [](const std::filesystem::path& p)
    {
        std::ifstream in(p, std::ios::binary);
        return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    };
    CHECK(slurp(b) == "a\n");
    CHECK((::GetFileAttributesW(b.c_str()) & FILE_ATTRIBUTE_READONLY) != 0);
    CHECK(slurp(ro) == "ro\n");
    CHECK((::GetFileAttributesW(ro.c_str()) & FILE_ATTRIBUTE_READONLY) != 0);
}
#endif   // _WIN32
