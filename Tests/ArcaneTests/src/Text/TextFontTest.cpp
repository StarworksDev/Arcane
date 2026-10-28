// Text editor TE2-12 (spec s5.1): text documents draw with editor.text.font --
// the mono face itself unless a different family is asked for.
#include <catch2/catch_test_macros.hpp>

#include "Widgets/EditorFonts.hpp"

#include <imgui.h>
#include <imgui_internal.h>

#include <filesystem>

using namespace Arcane::Editor;

namespace
{
    struct ScopedFontContext
    {
        ImGuiContext* prev = ImGui::GetCurrentContext();
        ImGuiContext* ctx = ImGui::CreateContext();
        ScopedFontContext()
        {
            ImGui::SetCurrentContext(ctx);
            ctx->DebugLogFlags &= ~ImGuiDebugLogFlags_OutputToTTY;
        }
        ~ScopedFontContext()
        {
            ForgetEditorFonts();
            ImGui::DestroyContext(ctx);
            ImGui::SetCurrentContext(prev);
        }
    };
}

TEST_CASE("text font: WithTextFace resolves the family and clears it when it is the mono face", "[text-view]")
{
    const std::filesystem::path exe = "C:/fake/exe";
    const auto families = ListEditorFontFamilies(exe, {});
    const EditorFontRequest base = DefaultEditorFontRequest(exe);
    CHECK(WithTextFace(base, families, "JetBrains Mono").textFace.empty());
    CHECK(WithTextFace(base, families, "Roboto").textFace == families[1].file);
    CHECK(WithTextFace(base, families, "No Such Family").textFace.empty());   // falls back to JetBrains Mono == mono
}

TEST_CASE("text font: the text face is the mono face unless another family is installed for it", "[text-view]")
{
    // Runs from the exe dir: ArcaneTests' postbuild stages the bundled fonts there.
    const std::filesystem::path exe = std::filesystem::current_path();
    const auto families = ListEditorFontFamilies(exe, {});
    {
        const ScopedFontContext scope;
        const EditorFontSet& fonts = InstallEditorFonts(WithTextFace(DefaultEditorFontRequest(exe), families, "JetBrains Mono"));
        REQUIRE(fonts.mono != nullptr);
        CHECK(fonts.text == fonts.mono);
        CHECK(ImGui::GetIO().Fonts->Fonts.Size == 4);
    }
    {
        const ScopedFontContext scope;
        const EditorFontSet& fonts = InstallEditorFonts(WithTextFace(DefaultEditorFontRequest(exe), families, "Roboto"));
        REQUIRE(fonts.text != nullptr);
        CHECK(fonts.text != fonts.mono);
        CHECK(ImGui::GetIO().Fonts->Fonts.Size == 5);
        CHECK(ImGui::GetIO().Fonts->Fonts[0] == fonts.interRegular);   // the UI face stays Fonts[0]
    }
}
