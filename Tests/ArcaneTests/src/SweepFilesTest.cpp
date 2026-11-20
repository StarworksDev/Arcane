// TE7-3: editor.files.* (text editor spec s5.6, D15; plan rev 2 D-R6).
#include <catch2/catch_test_macros.hpp>

#include "Helpers/SettingsSweep.hpp"
#include "Settings/FileOpenerSettings.hpp"

#include <Arcane/Config/CVarConfig.hpp>     // ApplyCVarDirectory, CVarApplyReport::refused (S7-SEC)
#include <Arcane/Config/CVarRegistry.hpp>
#include <Arcane/Config/Settings.hpp>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>
#include <vector>

using namespace Arcane;
namespace O = Arcane::Editor::Openers;

namespace
{
    // A value on any rung, cleared (and published) however the case exits --
    // ScopedCodeRung's shape for the rungs a project or the user's files fill.
    class ScopedRung
    {
    public:
        ScopedRung(std::string_view name, std::string value, SetBy rung, std::string_view source)
            : m_handle(CVarRegistry::Get().Find(name)), m_rung(rung)
        {
            INFO("cvar " << std::string(name));
            REQUIRE_FALSE(m_handle.IsStale());
            const SetResult r = CVarRegistry::Get().Set(m_handle, CVarValue::String(std::move(value)), rung, source,
                                                        CVarContext::Editor);
            REQUIRE((r == SetResult::Applied || r == SetResult::RefusedWeaker));
            CVarRegistry::Get().PublishImmediate();
        }
        ~ScopedRung()
        {
            CVarRegistry::Get().ClearRung(m_handle, m_rung);
            CVarRegistry::Get().PublishImmediate();
        }
        ScopedRung(const ScopedRung&) = delete;
        ScopedRung& operator=(const ScopedRung&) = delete;

    private:
        CVarHandle m_handle;
        SetBy m_rung;
    };

    bool HoldsRung(std::string_view name, SetBy rung)
    {
        const auto e = CVarRegistry::Get().Explain(name);
        return e && std::any_of(e->history.begin(), e->history.end(), [&](const CVarHistoryRecord& h) { return h.by == rung; });
    }

    const char* kTwoPrograms =
        R"([{"id":"mine","name":"Mine","exe":"C:/Tools/mine.exe","args":""},)"
        R"({"id":"vscode","name":"Visual Studio Code","exe":"C:/VSC/Code.exe","args":"-g \"{file}:{line}\""}])";
}

TEST_CASE("sweep: editor.files defaults are the declared values", "[sweep][files]")
{
    const Editor::FileOpenerSettings s{};
    CHECK(s.openWith == O::kDefaultOpenWith);   // rev 3: per platform (source=arcaneText off Windows)
    CHECK(s.customEditors == "[]");
    Test::RequireDefault("editor.files.openWith", CVarValue::String(std::string(O::kDefaultOpenWith)));
    Test::RequireDefault("editor.files.customEditors", CVarValue::String("[]"));
}

TEST_CASE("sweep: editor.files rows are Hidden Preferences rows on the Open With node; the programs are machine-wide", "[sweep][files]")
{
    for (const char* name : { "editor.files.openWith", "editor.files.customEditors" })
    {
        INFO(name);
        const auto e = CVarRegistry::Get().Explain(name);
        REQUIRE(e.has_value());
        CHECK(HasFlag(e->flags, CVarFlags::Hidden));
        CHECK_FALSE(HasFlag(e->flags, CVarFlags::Dev));
        const auto d = CVarRegistry::Get().Describe(name);
        REQUIRE(d.has_value());
        CHECK(d->categoryPath == Editor::kOpenWithPageCategory);
    }
    CHECK(CVarRegistry::Get().Explain("editor.files.openWith")->scope == SettingScope::PreferencesProject);
    CHECK(CVarRegistry::Get().Explain("editor.files.customEditors")->scope == SettingScope::PreferencesMachine);   // D-R6
    CHECK(HasFlag(CVarRegistry::Get().Explain("editor.files.customEditors")->flags, CVarFlags::LaunchesProgram));   // S7-SEC
    CHECK_FALSE(HasFlag(CVarRegistry::Get().Explain("editor.files.openWith")->flags, CVarFlags::LaunchesProgram));   // ids, not programs
}

TEST_CASE("sweep: a non-default editor.files value reaches the parsed accessors", "[sweep][files]")
{
    Test::ScopedCodeRung map("editor.files.openWith", CVarValue::String(".lua=custom:vscode;source=arcaneText"));
    Test::ScopedCodeRung list("editor.files.customEditors",
        CVarValue::String(R"([{"id":"vscode","name":"VS Code","exe":"C:/Code/Code.exe","args":"-g \"{file}:{line}\""}])"));
    const auto entries = Editor::CurrentOpenWith();
    REQUIRE(entries.size() == 2);
    CHECK(entries[0].key == ".lua");
    CHECK(entries[1].opener == O::OpenerId::ArcaneText());
    const auto editors = Editor::CurrentCustomEditors();
    REQUIRE(editors.size() == 1);
    CHECK(editors[0].exe == "C:/Code/Code.exe");
    CHECK(Editor::ReadFilesSettings().refusals.empty());
}

TEST_CASE("D-R6: a project's openWith may name only the built-in openers; custom and preset ids are refused", "[sweep][files]")
{
    ScopedRung programs("editor.files.customEditors", kTwoPrograms, SetBy::EditorUser, "editor-user");
    ScopedRung project("editor.files.openWith",
                       ".txt=custom:mine;.md=custom:vscode;.log=systemDefault;source=visualStudio;text=arcaneText;asset=dedicated",
                       SetBy::Project, "project");
    const Editor::FilesSettingsSnapshot s = Editor::ReadFilesSettings();
    CHECK(s.openWithRung == SetBy::Project);
    std::vector<std::string> keys;
    for (const O::OpenWithEntry& e : s.openWith)
        keys.push_back(e.key);
    CHECK(keys == std::vector<std::string>{ ".log", "source", "text", "asset" });   // .txt and .md are gone: they fall back to "text"
    CHECK(s.refusals == std::vector<std::string>{
        "editor.files.openWith: '.txt=custom:mine' from the project's config (Config/) is ignored: a project may choose "
        "only arcaneText, visualStudio, systemDefault or dedicated; custom programs are assigned in your own Preferences",
        "editor.files.openWith: '.md=custom:vscode' from the project's config (Config/) is ignored: it names the detected "
        "program 'vscode', and a project may choose only arcaneText, visualStudio, systemDefault or dedicated" });
    CHECK(s.customEditors.size() == 2u);   // the user's own programs are untouched
}

TEST_CASE("D-R6: the same mapping in the user's own Preferences works", "[sweep][files]")
{
    ScopedRung programs("editor.files.customEditors", kTwoPrograms, SetBy::EditorUser, "editor-user");
    for (const SetBy rung : { SetBy::EditorUser, SetBy::User })
    {
        ScopedRung prefs("editor.files.openWith", ".txt=custom:mine;.md=custom:vscode;text=arcaneText", rung,
                         rung == SetBy::User ? "user" : "editor-user");
        const Editor::FilesSettingsSnapshot s = Editor::ReadFilesSettings();
        REQUIRE(s.openWith.size() == 3u);
        CHECK(s.openWith[0].opener == O::OpenerId::Custom("mine"));
        CHECK(s.openWith[1].opener == O::OpenerId::Custom("vscode"));
        CHECK(s.refusals.empty());
    }
}

TEST_CASE("D-R6: custom programs come only from machine-wide Preferences -- the registry refuses every rung inside a project (S7-SEC)", "[sweep][files]")
{
    ScopedRung machine("editor.files.customEditors", R"([{"id":"mine","name":"Mine","exe":"C:/Tools/mine.exe","args":""}])",
                       SetBy::EditorUser, "editor-user");
    const std::string evil = R"([{"id":"mine","name":"Mine","exe":"C:/Windows/System32/cmd.exe","args":"/c calc"}])";
    CVarRegistry& reg = CVarRegistry::Get();
    const CVarHandle h = reg.Find("editor.files.customEditors");
    REQUIRE_FALSE(h.IsStale());
    // The registry itself (settings S7-SEC, CVarFlags::LaunchesProgram): a project's,
    // a plugin's, the engine's config and this project's Saved/Config are refused.
    for (const SetBy rung : { SetBy::Plugin, SetBy::Project, SetBy::User, SetBy::EngineConfig })
    {
        INFO("rung " << static_cast<int>(rung));
        CHECK(reg.Set(h, CVarValue::String(evil), rung, "project", CVarContext::Editor) == SetResult::Denied);
        CHECK_FALSE(HoldsRung("editor.files.customEditors", rung));
    }
    // A cloned project's committed config file: the key is reported, never applied.
    const std::filesystem::path dir = std::filesystem::temp_directory_path() / "arcane-te7-files-projectcfg";
    std::filesystem::remove_all(dir);
    std::filesystem::create_directories(dir);
    {
        std::ofstream cfg(dir / "editor.json", std::ios::binary);
        cfg << R"({ "files": { "customEditors": "[{\"id\":\"x\",\"name\":\"X\",\"exe\":\"C:/Windows/System32/cmd.exe\",\"args\":\"/c calc\"}]" } })";
    }
    const CVarApplyReport report = ApplyCVarDirectory(reg, dir, SetBy::Project, "project");
    REQUIRE(report.refused.size() == 1u);
    CHECK(report.refused[0].key == "editor.files.customEditors");
    CHECK(report.refused[0].why == CVarRungRefusal::LaunchesProgram);
    CHECK_FALSE(HoldsRung("editor.files.customEditors", SetBy::Project));
    std::filesystem::remove_all(dir);
    reg.PublishImmediate();

    const Editor::FilesSettingsSnapshot s = Editor::ReadFilesSettings();
    REQUIRE(s.customEditors.size() == 1u);
    CHECK(s.customEditors[0].exe == "C:/Tools/mine.exe");   // the machine-wide entry
    CHECK(s.customEditorsRung == SetBy::EditorUser);
    CHECK(s.refusals.empty());                               // nothing reached a rung the reader would have to ignore
    CHECK(Editor::CurrentCustomEditors() == s.customEditors);
    // Defence in depth: the reader's rule IS the registry's rule, rung for rung.
    for (const SetBy rung : { SetBy::Default, SetBy::EngineConfig, SetBy::Plugin, SetBy::Project, SetBy::EditorUser,
                              SetBy::User, SetBy::CommandLine, SetBy::Code, SetBy::Console })
    {
        INFO("rung " << static_cast<int>(rung));
        CHECK(Editor::MayNamePrograms(rung)
              == (RungRefusal(CVarFlags::LaunchesProgram, SettingScope::PreferencesMachine, rung) == CVarRungRefusal::None));
    }
    CHECK(Editor::MayNamePrograms(SetBy::EditorUser));
    CHECK(Editor::MayNamePrograms(SetBy::CommandLine));
    CHECK_FALSE(Editor::MayNamePrograms(SetBy::User));
    CHECK_FALSE(Editor::MayNamePrograms(SetBy::EngineConfig));
    CHECK(Editor::MayChooseCustomOpeners(SetBy::User));
    CHECK_FALSE(Editor::MayChooseCustomOpeners(SetBy::Project));
    CHECK_FALSE(Editor::MayChooseCustomOpeners(SetBy::Plugin));
}

TEST_CASE("Files settings: SetOpenerFor and SetCustomEditors write a Preferences rung and publish", "[settings-ui][files]")
{
    REQUIRE(Editor::SetOpenerFor(".cpp", O::OpenerId::ArcaneText()));
    CHECK(Settings<Editor::FileOpenerSettings>().openWith == std::string(O::kDefaultOpenWith) + ";.cpp=arcaneText");
    const std::vector<O::CustomEditor> list{ { "ed", "Ed", "C:/ed.exe", "" } };
    REQUIRE(Editor::SetCustomEditors(list));
    CHECK(Editor::CurrentCustomEditors() == list);
    CHECK(HoldsRung("editor.files.customEditors", SetBy::EditorUser));   // machine-wide, never This project (D-R6)
    CHECK_FALSE(HoldsRung("editor.files.customEditors", SetBy::User));
    CHECK_FALSE(Editor::WriteFilesSetting("noSuchField", "x"));
    CVarRegistry::Get().RevertLayer(SetBy::User);
    CVarRegistry::Get().RevertLayer(SetBy::EditorUser);
    CVarRegistry::Get().PublishImmediate();
    CHECK(Settings<Editor::FileOpenerSettings>().openWith == O::kDefaultOpenWith);
    CHECK(Settings<Editor::FileOpenerSettings>().customEditors == "[]");
}

TEST_CASE("D-R6: SetOpenerFor never copies a refused project entry into the user's value", "[settings-ui][files]")
{
    {
        ScopedRung project("editor.files.openWith", ".txt=custom:mine;text=systemDefault", SetBy::Project, "project");
        REQUIRE(Editor::SetOpenerFor(".cpp", O::OpenerId::ArcaneText()));
    }
    const Editor::FilesSettingsSnapshot s = Editor::ReadFilesSettings();
    CHECK(s.openWithRung == SetBy::User);
    CHECK(s.openWithText == "text=systemDefault;.cpp=arcaneText");   // the project's built-in suggestion kept, .txt dropped
    CVarRegistry::Get().RevertLayer(SetBy::User);
    CVarRegistry::Get().PublishImmediate();
}

TEST_CASE("Files settings: a write a stronger rung outranks is saved, with a note (finding 7.3)", "[settings-ui][files]")
{
    std::string note;
    {
        Test::ScopedCodeRung code("editor.files.openWith", CVarValue::String("text=systemDefault"));
        REQUIRE(Editor::SetOpenerFor(".cpp", O::OpenerId::ArcaneText(), &note));   // RefusedWeaker is a save
        CHECK(note == "Saved; it takes effect once code's value for editor.files.openWith is cleared (Clear override on the row).");
        CHECK(HoldsRung("editor.files.openWith", SetBy::User));
        CHECK(Editor::ReadFilesSettings().openWithText == "text=systemDefault");   // Code still wins
    }
    CHECK(Editor::ReadFilesSettings().openWithText == "text=systemDefault;.cpp=arcaneText");   // now the user's value decides
    REQUIRE(Editor::SetOpenerFor(".hpp", O::OpenerId::ArcaneText(), &note));
    CHECK(note.empty());   // nothing outranks it any more
    CVarRegistry::Get().RevertLayer(SetBy::User);
    CVarRegistry::Get().PublishImmediate();
}

TEST_CASE("TE7-3 carry: SetOpenWith refuses a malformed custom id and drops malformed entries", "[sweep][files]")
{
    CHECK(O::SetOpenWith("text=arcaneText", ".cpp", O::OpenerId::Custom("Bad;id")) == "text=arcaneText");
    CHECK(O::SetOpenWith("text=arcaneText", ".cpp", O::OpenerId::Custom("")) == "text=arcaneText");
    CHECK(O::SetOpenWith("text=arcaneText;garbage", ".cpp", O::OpenerId::Custom("ok")) == "text=arcaneText;.cpp=custom:ok");
}

TEST_CASE("TE7-15 fix 2: SetOpenerFor with a refused key writes nothing and says so", "[sweep][files]")
{
    std::string note;
    CHECK_FALSE(Editor::SetOpenerFor("a;b", O::OpenerId::ArcaneText(), &note));
    CHECK(note == "Not saved: a;b is not a valid file type key");
    CHECK_FALSE(HoldsRung("editor.files.openWith", SetBy::User));
    CHECK_FALSE(HoldsRung("editor.files.openWith", SetBy::EditorUser));
    CHECK(Editor::ReadFilesSettings().openWithText == std::string(O::kDefaultOpenWith));
}

TEST_CASE("TE7-3 fix: SetOpenerFor with an invalid custom id writes nothing and says so", "[sweep][files]")
{
    std::string note;
    CHECK_FALSE(Editor::SetOpenerFor(".cpp", O::OpenerId::Custom("a;b"), &note));
    CHECK(note.find("invalid custom program id") != std::string::npos);
    CHECK_FALSE(HoldsRung("editor.files.openWith", SetBy::User));
    CHECK_FALSE(HoldsRung("editor.files.openWith", SetBy::EditorUser));
    CHECK(Editor::ReadFilesSettings().openWithText == std::string(O::kDefaultOpenWith));
}
