// TE7-8: FileOpener with recording backends (text editor spec s5.6).
#include <catch2/catch_test_macros.hpp>

#include "Helpers/SettingsSweep.hpp"            // ScopedCodeRung
#include "Panels/DiagnosticStore.hpp"
#include "Project/Openers/FileOpener.hpp"

#include <Arcane/Config/CVarRegistry.hpp>

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace fs = std::filesystem;
using namespace Arcane::Editor::Openers;
using Arcane::CVarValue;

namespace
{
    std::string Pos(std::optional<FilePosition> at)
    {
        return at ? "@" + std::to_string(at->line) + ":" + std::to_string(at->column) : std::string();
    }

    std::vector<std::string> Messages(const Arcane::Editor::DiagnosticStore& store)
    {
        std::vector<std::string> out;
        for (const Arcane::Diagnostic& d : store.Snapshot())
            out.push_back(d.message);
        return out;
    }

    // A value on any rung (a project's config, the machine-wide Preferences),
    // cleared and published however the case exits.
    class ScopedRung
    {
    public:
        ScopedRung(std::string_view name, std::string value, Arcane::SetBy rung, std::string_view source)
            : m_handle(Arcane::CVarRegistry::Get().Find(name)), m_rung(rung)
        {
            REQUIRE_FALSE(m_handle.IsStale());
            const Arcane::SetResult r = Arcane::CVarRegistry::Get().Set(m_handle, CVarValue::String(std::move(value)), rung,
                                                                        source, Arcane::CVarContext::Editor);
            REQUIRE((r == Arcane::SetResult::Applied || r == Arcane::SetResult::RefusedWeaker));
            Arcane::CVarRegistry::Get().PublishImmediate();
        }
        ~ScopedRung()
        {
            Arcane::CVarRegistry::Get().ClearRung(m_handle, m_rung);
            Arcane::CVarRegistry::Get().PublishImmediate();
        }
        ScopedRung(const ScopedRung&) = delete;
        ScopedRung& operator=(const ScopedRung&) = delete;

    private:
        Arcane::CVarHandle m_handle;
        Arcane::SetBy m_rung;
    };

    struct Recorder
    {
        std::vector<std::string> calls;
        bool textOpen = false, dedicated = false, isText = true;
        OpenOutcome next{ true, {}, nullptr };

        FileOpenerBackends Backends()
        {
            FileOpenerBackends b;
            b.isOpenInTextDocument = [this](const fs::path&) { return textOpen; };
            b.hasDedicatedEditor   = [this](const fs::path&) { return dedicated; };
            b.isText               = [this](const fs::path&) { return isText; };
            b.openArcaneText = [this](const fs::path& p, std::optional<FilePosition> at) {
                calls.push_back("text:" + p.filename().string() + Pos(at));
                return next;
            };
            b.openDedicated = [this](const fs::path& p) {
                calls.push_back("dedicated:" + p.filename().string());
                return next;
            };
            b.openVisualStudio = [this](const fs::path& p, std::optional<FilePosition> at) {
                calls.push_back("vs:" + p.filename().string() + Pos(at));
                return next;
            };
            b.openSystemDefault = [this](const fs::path& p) {
                calls.push_back("system:" + p.filename().string());
                return next;
            };
            b.openCustom = [this](const CustomEditor& e, const fs::path& p, std::optional<FilePosition> at) {
                calls.push_back("custom:" + e.id + ":" + p.filename().string() + Pos(at));
                return next;
            };
            return b;
        }
    };
}

TEST_CASE("PositionFrom: 1-based, column defaults to 1, no line = no position", "[text-openers]")
{
    CHECK_FALSE(PositionFrom(0, 5).has_value());
    CHECK(PositionFrom(12, 0) == FilePosition{ 12, 1 });
    CHECK(PositionFrom(12, 4) == FilePosition{ 12, 4 });
}

TEST_CASE("FileOpener: defaults send .cpp to Visual Studio with its position and other text to the Arcane Text Editor", "[text-openers]")
{
    // Pinned: the built-in default is Visual Studio on Windows only (rev 3); the backends just record.
    Arcane::Test::ScopedCodeRung map("editor.files.openWith", CVarValue::String("source=visualStudio;text=arcaneText;asset=dedicated"));
    Recorder rec;
    FileOpener files(rec.Backends());
    CHECK(files.Open("D:/p/Game.cpp", FilePosition{ 12, 4 }).opener == OpenerId::VisualStudio());
    CHECK(files.Open("D:/p/README.md").ok);
    rec.isText = false;
    rec.dedicated = true;
    CHECK(files.Open("D:/p/Brick.arcmat").opener == OpenerId::Dedicated());
    rec.dedicated = false;
    CHECK(files.Open("D:/p/crash.dmp").opener == OpenerId::SystemDefault());
    CHECK(rec.calls == std::vector<std::string>{ "vs:Game.cpp@12:4", "text:README.md", "dedicated:Brick.arcmat", "system:crash.dmp" });
    rec.textOpen = true;
    const FileFacts f = files.FactsFor("D:/p/a.md");   // what Open and the Open With menus decide on (7.13)
    CHECK(f.openInTextDocument);
    CHECK_FALSE(f.hasDedicatedEditor);
    CHECK_FALSE(f.isText);
}

TEST_CASE("FileOpener: the setting moves .cpp to the Arcane Text Editor; an open text tab wins over Visual Studio", "[text-openers]")
{
    Recorder rec;
    FileOpener files(rec.Backends());
    {
        Arcane::Test::ScopedCodeRung map("editor.files.openWith", CVarValue::String("source=arcaneText;text=arcaneText;asset=dedicated"));
        CHECK(files.Open("D:/p/Game.cpp").opener == OpenerId::ArcaneText());
    }
    rec.textOpen = true;
    const OpenResult r = files.Open("D:/p/Game.cpp", FilePosition{ 3, 1 });
    CHECK(r.reason == ResolveReason::AlreadyOpen);
    CHECK(rec.calls == std::vector<std::string>{ "text:Game.cpp", "text:Game.cpp@3:1" });
}

TEST_CASE("FileOpener: a custom opener receives its CustomEditor; Open With overrides the map; a one-off program needs no entry", "[text-openers]")
{
    Arcane::Test::ScopedCodeRung list("editor.files.customEditors",
        CVarValue::String(R"([{"id":"vscode","name":"Visual Studio Code","exe":"C:/VSC/Code.exe","args":"-g \"{file}:{line}:{col}\""}])"));
    Arcane::Test::ScopedCodeRung map("editor.files.openWith",
        CVarValue::String(".lua=custom:vscode;source=visualStudio;text=arcaneText;asset=dedicated"));
    Recorder rec;
    FileOpener files(rec.Backends());
    CHECK(files.Open("D:/p/init.lua", FilePosition{ 2, 5 }).ok);
    CHECK(files.OpenWith("D:/p/init.lua", OpenerId::SystemDefault()).reason == ResolveReason::Explicit);
    CHECK(files.OpenWithProgram(CustomEditor{ "once", "Once", "C:/once.exe", "" }, "D:/p/init.lua").ok);
    CHECK(rec.calls == std::vector<std::string>{ "custom:vscode:init.lua@2:5", "system:init.lua", "custom:once:init.lua" });
}

TEST_CASE("FileOpener: a failing opener publishes a Problems row and offers the Arcane Text Editor for a text file", "[text-openers]")
{
    Arcane::Editor::DiagnosticStore store;
    store.InstallAsEngineSink();
    Arcane::Test::ScopedCodeRung map("editor.files.openWith", CVarValue::String("source=visualStudio;text=arcaneText;asset=dedicated"));
    Recorder rec;
    rec.next = OpenOutcome{ false, "no Visual Studio install found (vswhere found no devenv.exe)", nullptr };
    FileOpener files(rec.Backends());

    const OpenResult r = files.Open("D:/p/Game.cpp", FilePosition{ 7, 2 });
    CHECK_FALSE(r.ok);
    std::vector<Arcane::Diagnostic> rows = store.Snapshot();
    REQUIRE(rows.size() == 1);
    CHECK(rows[0].code == "files.open.failed");
    CHECK(rows[0].severity == Arcane::DiagSeverity::Warning);
    CHECK(rows[0].message == "Could not open Game.cpp with Visual Studio: no Visual Studio install found (vswhere found no devenv.exe)");
    CHECK(rows[0].locator.kind == Arcane::DiagLocator::Kind::File);
    CHECK(rows[0].locator.line == 7);
    CHECK(rows[0].locator.col == 2);
    REQUIRE(files.PendingOffer().has_value());
    CHECK(files.PendingOffer()->offerArcaneText);
    CHECK(files.OfferSerial() == 1u);

    rec.next = OpenOutcome{ true, {}, nullptr };
    const OpenResult accepted = files.AcceptOffer();
    CHECK(accepted.ok);
    CHECK(accepted.opener == OpenerId::ArcaneText());
    CHECK(rec.calls.back() == "text:Game.cpp@7:2");
    CHECK_FALSE(files.PendingOffer().has_value());
    CHECK(store.Snapshot().empty());   // the successful open cleared the file's row
}

TEST_CASE("FileOpener: no offer for a binary file, nor when the Arcane Text Editor itself failed", "[text-openers]")
{
    Arcane::Editor::DiagnosticStore store;
    store.InstallAsEngineSink();
    Recorder rec;
    rec.next = OpenOutcome{ false, "No program is associated with this file type", nullptr };
    rec.isText = false;
    FileOpener files(rec.Backends());
    (void)files.Open("D:/p/crash.dmp");
    CHECK_FALSE(files.PendingOffer().has_value());
    rec.isText = true;
    (void)files.OpenWith("D:/p/a.md", OpenerId::ArcaneText());
    CHECK_FALSE(files.PendingOffer().has_value());
    CHECK(store.Snapshot().size() == 2);
    CHECK(files.Failures().size() == 2);
    files.ClearFailures();
    CHECK(store.Snapshot().empty());
}

TEST_CASE("FileOpener: skipped entries and malformed settings publish under files:openWith", "[text-openers]")
{
    Arcane::Editor::DiagnosticStore store;
    store.InstallAsEngineSink();
    Arcane::Test::ScopedCodeRung map("editor.files.openWith",
        CVarValue::String(".lua=custom:gone;.x=nope;source=visualStudio;text=arcaneText;asset=dedicated"));
    Recorder rec;
    FileOpener files(rec.Backends());
    CHECK(files.Open("D:/p/init.lua").opener == OpenerId::ArcaneText());
    CHECK(Messages(store) == std::vector<std::string>{
        "editor.files.openWith: '.x=nope': 'nope' is not an opener (arcaneText, visualStudio, systemDefault, dedicated, custom:<id>)",
        "editor.files.openWith: .lua=custom:gone: no such entry in editor.files.customEditors" });
}

TEST_CASE("FileOpener: settings rows follow the settings, not the last file opened (7.4)", "[text-openers]")
{
    Arcane::Editor::DiagnosticStore store;
    store.InstallAsEngineSink();
    Recorder rec;
    rec.dedicated = false;
    FileOpener files(rec.Backends());
    {
        Arcane::Test::ScopedCodeRung map("editor.files.openWith",
            CVarValue::String(".lua=custom:gone;.md=dedicated;text=dedicated;source=visualStudio;asset=dedicated"));
        files.RefreshConfigProblems();   // no open at all: the rows are there
        const std::vector<std::string> expected{
            "editor.files.openWith: .lua=custom:gone: no such entry in editor.files.customEditors",
            "editor.files.openWith: .md=dedicated: no Arcane editor opens .md files",
            "editor.files.openWith: text=dedicated: a text file has no Arcane editor (use asset=dedicated)" };
        CHECK(Messages(store) == expected);
        (void)files.Open("D:/p/notes.txt");   // an unrelated file: the .lua and .md rows stay
        CHECK(Messages(store) == expected);
        (void)files.Open("D:/p/init.lua");
        CHECK(Messages(store) == expected);
    }
    files.RefreshConfigProblems();   // the setting is gone (published): so are its rows
    CHECK(store.Snapshot().empty());
}

TEST_CASE("FileOpener: after a project switch clears the Problems store, ClearFailures lets the config rows come back (7.15)", "[text-openers]")
{
    Arcane::Editor::DiagnosticStore store;
    store.InstallAsEngineSink();
    Arcane::Test::ScopedCodeRung map("editor.files.openWith", CVarValue::String(".x=nope;text=arcaneText"));
    Recorder rec;
    FileOpener files(rec.Backends());
    files.RefreshConfigProblems();
    REQUIRE(store.Snapshot().size() == 1u);
    store.ClearAll();            // EditorApp::ResetPerProjectState: m_consoleDiag.store.ClearAll()
    files.ClearFailures();       // ... then m_files->ClearFailures()
    files.RefreshConfigProblems();
    REQUIRE(store.Snapshot().size() == 1u);
    CHECK(store.Snapshot()[0].code == "files.openWith.invalid");
}

TEST_CASE("FileOpener: a project's custom and preset openers fall back to the default with a refusal row; the same in Preferences works (D-R6)", "[text-openers]")
{
    Arcane::Editor::DiagnosticStore store;
    store.InstallAsEngineSink();
    ScopedRung programs("editor.files.customEditors",
        R"([{"id":"mine","name":"Mine","exe":"C:/Tools/mine.exe","args":""},)"
        R"({"id":"vscode","name":"Visual Studio Code","exe":"C:/VSC/Code.exe","args":""}])",
        Arcane::SetBy::EditorUser, "editor-user");
    Recorder rec;
    FileOpener files(rec.Backends());
    {
        ScopedRung project("editor.files.openWith", ".txt=custom:mine;.md=custom:vscode;text=arcaneText",
                           Arcane::SetBy::Project, "project");
        CHECK(files.Open("D:/p/notes.txt").opener == OpenerId::ArcaneText());   // the text default, not "mine"
        CHECK(files.Open("D:/p/README.md").opener == OpenerId::ArcaneText());   // the text default, not VS Code
        std::vector<std::string> refused;
        for (const Arcane::Diagnostic& d : store.Snapshot())
            if (d.code == "files.openWith.refused")
                refused.push_back(d.message);
        REQUIRE(refused.size() == 2u);
        CHECK(refused[0].starts_with("editor.files.openWith: '.txt=custom:mine' from the project's config (Config/) is ignored"));
        CHECK(refused[1].starts_with("editor.files.openWith: '.md=custom:vscode' from the project's config (Config/) is ignored: "
                                     "it names the detected program 'vscode'"));
    }
    {
        ScopedRung prefs("editor.files.openWith", ".txt=custom:mine;.md=custom:vscode;text=arcaneText",
                         Arcane::SetBy::EditorUser, "editor-user");
        CHECK(files.Open("D:/p/notes.txt").opener == OpenerId::Custom("mine"));
        CHECK(files.Open("D:/p/README.md").opener == OpenerId::Custom("vscode"));
        files.RefreshConfigProblems();
        CHECK(store.Snapshot().empty());   // nothing refused, nothing invalid
    }
    CHECK(rec.calls == std::vector<std::string>{ "text:notes.txt", "text:README.md", "custom:mine:notes.txt", "custom:vscode:README.md" });
}

TEST_CASE("FileOpener: a second failure of the same file replaces its row; a success clears it", "[text-openers]")
{
    Arcane::Editor::DiagnosticStore store;
    store.InstallAsEngineSink();
    Recorder rec;
    FileOpener files(rec.Backends());
    rec.next = OpenOutcome{ false, "first", nullptr };
    (void)files.OpenWith("D:/p/a.md", OpenerId::SystemDefault());
    rec.next = OpenOutcome{ false, "second", nullptr };
    (void)files.OpenWith("D:/p/a.md", OpenerId::SystemDefault());
    CHECK(Messages(store) == std::vector<std::string>{ "Could not open a.md with the system default program: second" });
    CHECK(files.Failures().size() == 1u);
    rec.next = OpenOutcome{ true, {}, nullptr };
    CHECK(files.Open("D:/p/a.md").ok);   // a plain Open success
    CHECK(store.Snapshot().empty());
    CHECK(files.Failures().empty());
}

TEST_CASE("FileOpener: an empty backend error reads unknown error", "[text-openers]")
{
    Arcane::Editor::DiagnosticStore store;
    store.InstallAsEngineSink();
    Recorder rec;
    rec.next = OpenOutcome{ false, {}, nullptr };
    FileOpener files(rec.Backends());
    (void)files.OpenWith("D:/p/a.md", OpenerId::SystemDefault());
    CHECK(Messages(store) == std::vector<std::string>{ "Could not open a.md with the system default program: unknown error" });
}

TEST_CASE("FileOpener: offers - DismissOffer, the serial bumps per offer, a later failure without an offer clears it", "[text-openers]")
{
    Arcane::Editor::DiagnosticStore store;
    store.InstallAsEngineSink();
    Recorder rec;
    rec.next = OpenOutcome{ false, "boom", nullptr };
    FileOpener files(rec.Backends());
    (void)files.OpenWith("D:/p/a.md", OpenerId::SystemDefault());
    CHECK(files.OfferSerial() == 1u);
    REQUIRE(files.PendingOffer().has_value());
    (void)files.OpenWith("D:/p/b.md", OpenerId::SystemDefault());
    CHECK(files.OfferSerial() == 2u);
    CHECK(files.PendingOffer()->path.filename() == "b.md");
    files.DismissOffer();
    CHECK_FALSE(files.PendingOffer().has_value());
    (void)files.OpenWith("D:/p/b.md", OpenerId::SystemDefault());
    CHECK(files.OfferSerial() == 3u);
    (void)files.OpenWith("D:/p/b.md", OpenerId::ArcaneText());   // the same path fails again, nothing to offer
    CHECK_FALSE(files.PendingOffer().has_value());
}

TEST_CASE("FileOpener: non-ASCII and invalid-byte extension keys refresh without throwing and publish invalid rows (R3-14)", "[text-openers]")
{
    Arcane::Editor::DiagnosticStore store;
    store.InstallAsEngineSink();
    Arcane::Test::ScopedCodeRung map("editor.files.openWith", CVarValue::String(".\xC3\xA9" "=dedicated;.\xFF" "=dedicated"));
    Recorder rec;
    rec.dedicated = false;
    FileOpener files(rec.Backends());
    REQUIRE_NOTHROW(files.RefreshConfigProblems());
    bool any = false;
    for (const Arcane::Diagnostic& d : store.Snapshot())
        any = any || d.code == "files.openWith.invalid";
    CHECK(any);
}
