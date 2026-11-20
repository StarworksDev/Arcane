// TE7-1: opener ids, the editor.files.openWith map and ResolveOpener (text
// editor spec s5.6). Pure.
#include <catch2/catch_test_macros.hpp>
#include <rapidcheck.h>
#include <rapidcheck/catch.h>

#include "Project/Openers/OpenerId.hpp"

#include <set>
#include <string>
#include <string_view>
#include <vector>

using namespace Arcane::Editor::Openers;

TEST_CASE("OpenerId: format and parse round-trip; malformed ids are refused", "[text-openers]")
{
    for (const OpenerId& id : { OpenerId::ArcaneText(), OpenerId::VisualStudio(), OpenerId::SystemDefault(),
                                OpenerId::Dedicated(), OpenerId::Custom("vscode"), OpenerId::Custom("nvim-wt") })
    {
        const std::optional<OpenerId> back = ParseOpenerId(FormatOpenerId(id));
        REQUIRE(back.has_value());
        CHECK(*back == id);
    }
    CHECK(FormatOpenerId(OpenerId::Custom("vscode")) == "custom:vscode");
    CHECK(ParseOpenerId("  visualStudio ") == OpenerId::VisualStudio());
    CHECK_FALSE(ParseOpenerId("notepad").has_value());
    CHECK_FALSE(ParseOpenerId("custom:").has_value());
    CHECK_FALSE(ParseOpenerId("custom:Bad Id").has_value());
    CHECK_FALSE(ParseOpenerId("custom:a;b").has_value());
    CHECK_FALSE(ParseOpenerId("custom:-lead").has_value());
    CHECK(IsValidCustomId("nvim-wt"));
    CHECK(IsValidCustomId("ed_2"));
    CHECK_FALSE(IsValidCustomId("Ed"));
}

TEST_CASE("PresetIds: the six detected presets, each a valid custom id", "[text-openers]")
{
    const std::vector<std::string_view> ids = PresetIds();
    CHECK(ids == std::vector<std::string_view>{ "vscode", "sublime", "notepadpp", "rider", "clion", "nvim-wt" });
    for (const std::string_view id : ids)
    {
        INFO(id);
        CHECK(IsValidCustomId(id));
        CHECK(IsPresetId(id));
    }
    CHECK_FALSE(IsPresetId("mine"));
    CHECK_FALSE(IsPresetId("VSCode"));   // ids are exact (lowercase by IsValidCustomId)
}

TEST_CASE("IsSourceExtension and NormaliseKey use the editor's one C/C++ list and one normaliser", "[text-openers]")
{
    for (const char* e : { ".c", ".cc", ".cpp", ".cxx", ".h", ".hh", ".hpp", ".hxx", ".inl", "CPP", " .Hpp " })
    {
        INFO(e);
        CHECK(IsSourceExtension(e));
    }
    CHECK_FALSE(IsSourceExtension(".hlsl"));
    CHECK_FALSE(IsSourceExtension(".c++"));   // TE2-15's IsCppSourcePath list is the nine; the C++ grammar claims more
    CHECK_FALSE(IsSourceExtension(""));
    CHECK(NormaliseKey(" .CPP ") == ".cpp");
    CHECK(NormaliseKey("Lua") == ".lua");
    CHECK(NormaliseKey(" Source ") == "source");
    CHECK(ExtensionOf("D:/p/Caf\xC3\xA9.MD") == ".md");
}

TEST_CASE("OpenWith map: parse normalises keys, folds repeats, reports bad entries", "[text-openers]")
{
    const std::vector<OpenWithEntry> v =
        ParseOpenWith(" .CPP = arcaneText ; LUA=custom:vscode;;Text=systemDefault;.x=nope;=arcaneText;.cpp=visualStudio");
    REQUIRE(v.size() == 3);
    CHECK(v[0].key == ".cpp");
    CHECK(v[0].opener == OpenerId::VisualStudio());   // a repeated key keeps its first position and its last value
    CHECK(v[1].key == ".lua");
    CHECK(v[1].opener == OpenerId::Custom("vscode"));
    CHECK(v[2].key == "text");
    CHECK(v[2].opener == OpenerId::SystemDefault());

    const std::vector<std::string> problems = ValidateOpenWith(".cpp=arcaneText;.x=nope;=arcaneText;nothing");
    REQUIRE(problems.size() == 3);
    CHECK(problems[0] == "'.x=nope': 'nope' is not an opener (arcaneText, visualStudio, systemDefault, dedicated, custom:<id>)");
    CHECK(problems[1] == "'=arcaneText' names no extension");
    CHECK(problems[2] == "'nothing' has no '='");
}

TEST_CASE("OpenWith map: Set replaces in place, appends, removes", "[text-openers]")
{
    const std::string base(kDefaultOpenWith);
    CHECK(SetOpenWith(base, "CPP", OpenerId::ArcaneText()) == base + ";.cpp=arcaneText");
    CHECK(SetOpenWith(base, "source", OpenerId::ArcaneText()) == "source=arcaneText;text=arcaneText;asset=dedicated");
    // Explicit base: kDefaultOpenWith names a different source opener off Windows.
    CHECK(SetOpenWith("source=visualStudio;text=arcaneText;asset=dedicated", "text", std::nullopt) == "source=visualStudio;asset=dedicated");
    CHECK(SetOpenWith("", ".md", OpenerId::Custom("vscode")) == ".md=custom:vscode");
}

TEST_CASE("OpenWith map: Format(Parse(x)) is a fixed point and keys stay unique", "[text-openers]")
{
    rc::prop("round trip", [] {
        const auto keys = *rc::gen::container<std::vector<std::string>>(
            rc::gen::element<std::string>(".c", ".lua", ".MD", "log", "text", "source", "asset", ".hpp"));
        std::string text;
        for (const std::string& k : keys)
        {
            const int pick = *rc::gen::inRange(0, 6);
            const std::optional<OpenerId> id =
                pick == 0 ? std::optional<OpenerId>(OpenerId::ArcaneText())
              : pick == 1 ? std::optional<OpenerId>(OpenerId::VisualStudio())
              : pick == 2 ? std::optional<OpenerId>(OpenerId::SystemDefault())
              : pick == 3 ? std::optional<OpenerId>(OpenerId::Dedicated())
              : pick == 4 ? std::optional<OpenerId>(OpenerId::Custom("ed-" + std::to_string(*rc::gen::inRange(0, 9))))
              : std::nullopt;
            text = SetOpenWith(text, k, id);
        }
        const std::vector<OpenWithEntry> entries = ParseOpenWith(text);
        RC_ASSERT(FormatOpenWith(entries) == text);
        RC_ASSERT(ValidateOpenWith(text).empty());
        std::set<std::string> seen;
        for (const OpenWithEntry& e : entries)
            RC_ASSERT(seen.insert(e.key).second);
    });
}

TEST_CASE("ResolveOpener: built-in defaults per group (spec s5.6)", "[text-openers]")
{
    const FileFacts text{ false, false, true };
    const FileFacts asset{ false, true, true };
    const FileFacts binary{ false, false, false };
    for (const char* f : { "a.c", "a.cc", "a.cpp", "a.cxx", "a.h", "a.hh", "a.hpp", "a.hxx", "a.inl", "A.CPP" })
    {
        INFO(f);
        const Resolution r = ResolveOpener(f, text, {}, {});
        CHECK(r.opener == BuiltInSourceOpener());   // Visual Studio on Windows, the Arcane Text Editor elsewhere (rev 3)
        CHECK(r.reason == ResolveReason::BuiltInDefault);
    }
    CHECK(ResolveOpener("notes.md", text, {}, {}).opener == OpenerId::ArcaneText());
    CHECK(ResolveOpener("Makefile", text, {}, {}).opener == OpenerId::ArcaneText());
    CHECK(ResolveOpener("brick.arcmat", asset, {}, {}).opener == OpenerId::Dedicated());
    CHECK(ResolveOpener("crash.dmp", binary, {}, {}).opener == OpenerId::SystemDefault());
    CHECK(GroupOf("x.hpp", asset) == FileGroup::Asset);   // an Arcane editor wins the group
}

TEST_CASE("ResolveOpener: the shipped default map answers by group key", "[text-openers]")
{
    const std::vector<OpenWithEntry> map = ParseOpenWith(kDefaultOpenWith);
    const Resolution cpp = ResolveOpener("D:/p/Game.cpp", FileFacts{ false, false, true }, map, {});
    CHECK(cpp.opener == BuiltInSourceOpener());   // rev 3: the shipped map follows the platform default
    CHECK(cpp.reason == ResolveReason::Group);
    CHECK(cpp.matchedKey == "source");
    const Resolution md = ResolveOpener("D:/p/README.md", FileFacts{ false, false, true }, map, {});
    CHECK(md.opener == OpenerId::ArcaneText());
    CHECK(md.matchedKey == "text");
    const Resolution mat = ResolveOpener("D:/p/brick.arcmat", FileFacts{ false, true, true }, map, {});
    CHECK(mat.opener == OpenerId::Dedicated());
    CHECK(mat.matchedKey == "asset");
    const Resolution dmp = ResolveOpener("D:/p/crash.dmp", FileFacts{ false, false, false }, map, {});
    CHECK(dmp.opener == OpenerId::SystemDefault());
    CHECK(dmp.reason == ResolveReason::BuiltInDefault);
}

TEST_CASE("ResolveOpener: explicit, then already open, then extension, then group, then default", "[text-openers]")
{
    const std::vector<OpenWithEntry> map = ParseOpenWith("source=visualStudio;.cpp=custom:vscode;text=systemDefault");
    const std::vector<std::string> customs{ "vscode" };
    FileFacts f{ false, false, true };

    Resolution r = ResolveOpener("a.cpp", f, map, customs);
    CHECK(r.opener == OpenerId::Custom("vscode"));
    CHECK(r.reason == ResolveReason::Extension);
    CHECK(r.matchedKey == ".cpp");

    r = ResolveOpener("a.hpp", f, map, customs);
    CHECK(r.opener == OpenerId::VisualStudio());
    CHECK(r.reason == ResolveReason::Group);

    r = ResolveOpener("a.md", f, map, customs);
    CHECK(r.opener == OpenerId::SystemDefault());

    f.openInTextDocument = true;
    r = ResolveOpener("a.cpp", f, map, customs);
    CHECK(r.opener == OpenerId::ArcaneText());
    CHECK(r.reason == ResolveReason::AlreadyOpen);

    r = ResolveOpener("a.cpp", f, map, customs, OpenerId::SystemDefault());
    CHECK(r.opener == OpenerId::SystemDefault());
    CHECK(r.reason == ResolveReason::Explicit);
}

TEST_CASE("ResolveOpener: entries that cannot apply are skipped and named", "[text-openers]")
{
    const std::vector<OpenWithEntry> map = ParseOpenWith(".lua=custom:gone;text=dedicated");
    const Resolution r = ResolveOpener("init.lua", FileFacts{ false, false, true }, map, {});
    CHECK(r.opener == OpenerId::ArcaneText());
    CHECK(r.reason == ResolveReason::BuiltInDefault);
    REQUIRE(r.skipped.size() == 2);
    CHECK(r.skipped[0] == ".lua=custom:gone: no such entry in editor.files.customEditors");
    CHECK(r.skipped[1] == "text=dedicated: no Arcane editor opens .lua files");

    const Resolution e = ResolveOpener("a.md", FileFacts{ false, false, true }, {}, {}, OpenerId::Dedicated());
    CHECK(e.opener == OpenerId::ArcaneText());
    REQUIRE(e.skipped.size() == 1);
    CHECK(e.skipped[0] == "Open With=dedicated: no Arcane editor opens .md files");
}
