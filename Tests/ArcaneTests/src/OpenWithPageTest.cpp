// TE7-15: Preferences > Editor > Files > Open With (text editor spec s5.6).
#include <catch2/catch_test_macros.hpp>

#include "Settings/FileOpenerSettings.hpp"
#include "Settings/OpenWithPage.hpp"
#include "Settings/SettingsModel.hpp"
#include "Helpers/SettingsSweep.hpp"   // ScopedCodeRung

#include <Arcane/Config/CVarRegistry.hpp>
#include <Arcane/Config/Settings.hpp>

#include <imgui.h>
#include <imgui_internal.h>

#include <algorithm>
#include <string>
#include <vector>

using namespace Arcane::Editor;
namespace O = Arcane::Editor::Openers;

TEST_CASE("Open With page: groups first with their effective opener, then extension rows sorted", "[settings-ui][files]")
{
    const std::vector<OpenWithRow> rows = OpenWithRows(".lua=custom:vscode;source=arcaneText;.cpp=visualStudio");
    REQUIRE(rows.size() == 5);
    CHECK(rows[0].key == "source");
    CHECK(rows[0].isGroup);
    CHECK(rows[0].explicitEntry);
    CHECK(rows[0].opener == O::OpenerId::ArcaneText());
    CHECK(rows[1].key == "text");
    CHECK_FALSE(rows[1].explicitEntry);
    CHECK(rows[1].opener == O::OpenerId::ArcaneText());     // the built-in default
    CHECK(rows[2].key == "asset");
    CHECK(rows[2].opener == O::OpenerId::Dedicated());
    CHECK(rows[3].key == ".cpp");
    CHECK(rows[4].key == ".lua");
    CHECK(rows[4].opener == O::OpenerId::Custom("vscode"));
}

TEST_CASE("Open With page: choices, labels, remove/add custom programs", "[settings-ui][files]")
{
    const std::vector<O::CustomEditor> customs{ { "vscode", "Visual Studio Code", "C:/VSC/Code.exe", "" } };
    const std::vector<O::OpenerId> plain = OpenerChoices(false, customs);
    CHECK(plain == std::vector<O::OpenerId>{ O::OpenerId::ArcaneText(), O::OpenerId::VisualStudio(),
                                             O::OpenerId::SystemDefault(), O::OpenerId::Custom("vscode") });
    CHECK(OpenerChoices(true, customs).front() == O::OpenerId::Dedicated());
    CHECK(OpenerLabel(O::OpenerId::Custom("vscode"), customs) == "Visual Studio Code");
    CHECK(OpenerLabel(O::OpenerId::Custom("gone"), customs) == "custom:gone (missing)");

    const FilesSettingsText in{ ".lua=custom:vscode;.md=custom:vscode;text=arcaneText", O::FormatCustomEditors(customs) };
    const FilesSettingsText removed = RemoveCustomEditor(in, "vscode");
    CHECK(removed.openWith == "text=arcaneText");
    CHECK(O::ParseCustomEditors(removed.customEditors).editors.empty());
    const FilesSettingsText added = AddCustomEditor(removed, customs[0]);
    CHECK(O::ParseCustomEditors(added.customEditors).editors == customs);
    CHECK(AddCustomEditor(added, customs[0]).customEditors == added.customEditors);   // an existing id is not added twice
}

TEST_CASE("Open With page: a project's refused openers are neither rows nor copied into an edit (D-R6)", "[settings-ui][files]")
{
    struct ProjectRung   // a Project-rung openWith, cleared however the case exits
    {
        Arcane::CVarHandle h = Arcane::CVarRegistry::Get().Find("editor.files.openWith");
        ProjectRung()
        {
            REQUIRE(Arcane::CVarRegistry::Get().Set(h, Arcane::CVarValue::String(".txt=custom:evil;.md=arcaneText"),
                                                    Arcane::SetBy::Project, "project") == Arcane::SetResult::Applied);
            Arcane::CVarRegistry::Get().PublishImmediate();
        }
        ~ProjectRung()
        {
            Arcane::CVarRegistry::Get().ClearRung(h, Arcane::SetBy::Project);
            Arcane::CVarRegistry::Get().PublishImmediate();
        }
    } project;
    const FilesSettingsSnapshot snap = ReadFilesSettings();
    REQUIRE(snap.refusals.size() == 1u);
    const FilesSettingsText text = PageSettingsText(snap);
    CHECK(text.openWith == ".md=arcaneText");
    std::vector<std::string> keys;
    for (const OpenWithRow& r : OpenWithRows(text.openWith))
        keys.push_back(r.key);
    CHECK(keys == std::vector<std::string>{ "source", "text", "asset", ".md" });
}

TEST_CASE("Open With page: the preview context is a sample C++ file at 42:7", "[settings-ui][files]")
{
    const O::TemplateContext c = PreviewContext("D:/Game", "D:/Game/Game.slnx");
    CHECK(c.file == std::filesystem::path("D:/Game") / "Source" / "Example.cpp");
    CHECK(c.line == 42u);
    CHECK(c.column == 7u);
    CHECK(c.solution == std::filesystem::path("D:/Game/Game.slnx"));
    CHECK(PreviewContext({}, {}).file.filename() == "Example.cpp");
}

TEST_CASE("Open With page: a browsed program fills the entry it was asked for", "[settings-ui][files]")
{
    REQUIRE(SetCustomEditors(std::vector<O::CustomEditor>{ { "ed", "Ed", "", "" } }));
    OpenWithPageState st;
    st.browseFor = "ed";
    REQUIRE(ApplyBrowsedProgram(st, "C:\\Tools\\ed.exe"));
    CHECK(CurrentCustomEditors().front().exe == "C:\\Tools\\ed.exe");
    CHECK(st.browseFor.empty());
    Arcane::CVarRegistry::Get().RevertLayer(Arcane::SetBy::User);
    Arcane::CVarRegistry::Get().RevertLayer(Arcane::SetBy::EditorUser);
    Arcane::CVarRegistry::Get().PublishImmediate();
}

TEST_CASE("Open With page: the Preferences tree has Editor/Files/Open With with the page; its raw rows are advanced", "[settings-ui][files]")
{
    Arcane::CVarRegistry& reg = Arcane::CVarRegistry::Get();
    SettingsModel m;
    m.SetPages({ SettingsPageRef{ Arcane::SettingScope::PreferencesProject, std::string(kOpenWithPageCategory), "Open With" } });
    m.Rebuild(reg, Arcane::SettingScope::PreferencesMachine);
    const SettingsTreeNode* node = m.Find(kOpenWithPageCategory);
    REQUIRE(node != nullptr);
    CHECK(node->label == "Open With");
    for (const char* name : { "editor.files.openWith", "editor.files.customEditors" })
        CHECK(std::find(node->cvars.begin(), node->cvars.end(), name) != node->cvars.end());
    const std::vector<std::string> basic = m.Visible(reg, "", SettingsModel::Filter::All, false);
    CHECK(std::find(basic.begin(), basic.end(), "editor.files.openWith") == basic.end());
    const std::vector<std::string> advanced = m.Visible(reg, "", SettingsModel::Filter::All, true);
    CHECK(std::find(advanced.begin(), advanced.end(), "editor.files.openWith") != advanced.end());
}

TEST_CASE("Open With page: draws balanced", "[settings-ui][files]")
{
    ImGuiContext* prev = ImGui::GetCurrentContext();
    ImGuiContext* ctx = ImGui::CreateContext();
    ImGui::SetCurrentContext(ctx);
    ImGuiIO& io = ImGui::GetIO();
    io.DisplaySize = ImVec2(1000, 900);
    io.IniFilename = nullptr;
    unsigned char* px = nullptr;
    int w = 0, h = 0;
    io.Fonts->GetTexDataAsRGBA32(&px, &w, &h);
    OpenWithPageState st;
    st.detect = [] {
        return std::vector<O::DetectedEditor>{ { O::CustomEditor{ "vscode", "Visual Studio Code", "C:/VSC/Code.exe", "-g \"{file}\"" }, "PATH" } };
    };
    st.detected = st.detect();
    st.detectRan = true;
    int drift = 0;
    for (int i = 0; i < 2; ++i)
    {
        io.DeltaTime = 1.0f / 60.0f;
        ImGui::NewFrame();
        ImGui::Begin("Page");
        const ImGuiContext& g = *ImGui::GetCurrentContext();
        const int c0 = g.ColorStack.Size, v0 = g.StyleVarStack.Size, i0 = g.CurrentWindow->IDStack.Size;
        DrawOpenWithPage(&st);
        drift += (g.ColorStack.Size - c0) + (g.StyleVarStack.Size - v0) + (g.CurrentWindow->IDStack.Size - i0);
        ImGui::End();
        ImGui::Render();
    }
    CHECK(drift == 0);
    ImGui::DestroyContext(ctx);
    ImGui::SetCurrentContext(prev);
}

TEST_CASE("Open With page: an outranked write leaves a note", "[settings-ui][files]")
{
    OpenWithPageState st;
    {
        Arcane::Test::ScopedCodeRung code("editor.files.openWith", Arcane::CVarValue::String("text=arcaneText"));
        CHECK_FALSE(WritePageSetting(st, "openWith", ".md=arcaneText"));
        CHECK_FALSE(st.lastNote.empty());
    }
    Arcane::CVarRegistry::Get().RevertLayer(Arcane::SetBy::User);
    Arcane::CVarRegistry::Get().RevertLayer(Arcane::SetBy::EditorUser);
    Arcane::CVarRegistry::Get().PublishImmediate();
}

TEST_CASE("Open With page: Remove program keeps the program when the openWith write is outranked", "[settings-ui][files]")
{
    REQUIRE(SetCustomEditors(std::vector<O::CustomEditor>{ { "ed", "Ed", "C:/ed.exe", "" } }));
    OpenWithPageState st;
    {
        Arcane::Test::ScopedCodeRung code("editor.files.openWith", Arcane::CVarValue::String(".lua=custom:ed"));
        const FilesSettingsText text{ ".lua=custom:ed", O::FormatCustomEditors(CurrentCustomEditors()) };
        CHECK_FALSE(RemoveProgram(st, text, "ed"));
        CHECK_FALSE(st.lastNote.empty());
        CHECK(CurrentCustomEditors().size() == 1u);
    }
    Arcane::CVarRegistry::Get().RevertLayer(Arcane::SetBy::User);
    Arcane::CVarRegistry::Get().RevertLayer(Arcane::SetBy::EditorUser);
    Arcane::CVarRegistry::Get().PublishImmediate();
}

TEST_CASE("Open With page: SetOpenWith refuses a key with ; = whitespace / or backslash", "[settings-ui][files]")
{
    for (const char* bad : { ".a;b", ".a=b", ".a b", ".a/b", ".a\\b", "." })
    {
        CHECK_FALSE(O::IsValidOpenWithKey(bad));
        CHECK(O::SetOpenWith("text=arcaneText", bad, O::OpenerId::ArcaneText()) == "text=arcaneText");
    }
    CHECK(O::IsValidOpenWithKey(".lua"));
    CHECK(O::SetOpenWith("", ".lua", O::OpenerId::ArcaneText()) == ".lua=arcaneText");
}
