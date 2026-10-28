// Text editor TE2-9 (spec s5.5): AltGr, Latin-letter and dead-key facts come
// from the layout itself (ToUnicodeEx / VkKeyScanExW / MapVirtualKeyExW), and a
// Labelled letter chord means the key's Latin VK letter on every layout.
// Layouts are loaded with KLF_NOTELLSHELL and unloaded only if this test loaded them.
#include <catch2/catch_test_macros.hpp>

#include "TextEditor/View/TextKeyboardLayout.hpp"
#include "Input/EditorActions.hpp"

#include <Arcane/Config/CVarRegistry.hpp>
#include <Arcane/Input/InputSnapshot.hpp>
#include <Arcane/Input/KeyLayout.hpp>

#include <imgui.h>

#include <algorithm>
#include <vector>

using namespace Arcane::Editor;

#if defined(_WIN32)   // R3-10: the layout cases load real Windows keyboard layouts
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

namespace
{
    class ScopedLayout
    {
    public:
        ScopedLayout(const wchar_t* klid, WORD expectedLanguage)
        {
            const int count = ::GetKeyboardLayoutList(0, nullptr);
            std::vector<HKL> before(static_cast<std::size_t>(count));
            ::GetKeyboardLayoutList(count, before.data());
            m_hkl = ::LoadKeyboardLayoutW(klid, KLF_NOTELLSHELL);
            m_loadedHere = m_hkl && std::find(before.begin(), before.end(), m_hkl) == before.end();
            // LoadKeyboardLayoutW answers with the system default when it cannot load the request.
            m_ok = m_hkl && LOWORD(reinterpret_cast<UINT_PTR>(m_hkl)) == expectedLanguage;
        }
        ~ScopedLayout()
        {
            if (m_loadedHere)
                ::UnloadKeyboardLayout(m_hkl);
        }
        ScopedLayout(const ScopedLayout&) = delete;
        ScopedLayout& operator=(const ScopedLayout&) = delete;
        [[nodiscard]] bool Ok() const { return m_ok; }
        [[nodiscard]] std::uintptr_t Id() const { return reinterpret_cast<std::uintptr_t>(m_hkl); }

    private:
        HKL  m_hkl = nullptr;
        bool m_loadedHere = false;
        bool m_ok = false;
    };
}

TEST_CASE("keyboard layout: US has no AltGr, Latin letters, '{' is Shift+[, no dead quote", "[text-input]")
{
    const ScopedLayout us(L"00000409", 0x0409);
    if (!us.Ok()) SKIP("the US layout could not be loaded");
    const KeyboardLayoutFacts f = QueryKeyboardLayoutFacts(us.Id());
    CHECK(f.layout == us.Id());
    CHECK_FALSE(f.hasAltGr);
    CHECK(f.lettersLatin);
    const auto k = KeyForCharacter(u'{', us.Id());
    REQUIRE(k.has_value());
    CHECK(k->vk == VK_OEM_4);
    CHECK(k->shift);
    CHECK_FALSE(k->ctrl);
    CHECK_FALSE(IsDeadKey(VK_OEM_7, us.Id()));
    CHECK(LatinLetterForScancode(ScancodeForVirtualKey('V', us.Id()), us.Id()) == 'v');
}

TEST_CASE("keyboard layout: German has AltGr ('{' = AltGr+7) and QWERTZ letters", "[text-input]")
{
    const ScopedLayout de(L"00000407", 0x0407);
    if (!de.Ok()) SKIP("the German layout could not be loaded");
    const KeyboardLayoutFacts f = QueryKeyboardLayoutFacts(de.Id());
    CHECK(f.hasAltGr);
    CHECK(f.lettersLatin);
    const auto k = KeyForCharacter(u'{', de.Id());
    REQUIRE(k.has_value());
    CHECK(k->vk == '7');
    CHECK(k->ctrl);
    CHECK(k->alt);
    CHECK(LatinLetterForScancode(0x2C, de.Id()) == 'y');   // the key in US-Z's place is labelled Y on QWERTZ
    CHECK(LatinLetterForScancode(0x15, de.Id()) == 'z');   // and US-Y's place is Z
}

TEST_CASE("keyboard layout: Polish (programmers) types letters with AltGr", "[text-input]")
{
    const ScopedLayout pl(L"00000415", 0x0415);
    if (!pl.Ok()) SKIP("the Polish layout could not be loaded");
    CHECK(QueryKeyboardLayoutFacts(pl.Id()).hasAltGr);
    const auto k = KeyForCharacter(u'ą', pl.Id());   // a-ogonek
    REQUIRE(k.has_value());
    CHECK(k->vk == 'A');
    CHECK(k->ctrl);
    CHECK(k->alt);
}

TEST_CASE("keyboard layout: US-International has AltGr and dead quote and grave keys", "[text-input]")
{
    const ScopedLayout intl(L"00020409", 0x0409);
    if (!intl.Ok()) SKIP("the US-International layout could not be loaded");
    CHECK(QueryKeyboardLayoutFacts(intl.Id()).hasAltGr);
    CHECK(IsDeadKey(VK_OEM_7, intl.Id()));   // ' and "
    CHECK(IsDeadKey(VK_OEM_3, intl.Id()));   // ` and ~
    CHECK_FALSE(IsDeadKey('A', intl.Id()));
}

TEST_CASE("keyboard layout: Russian and Greek letters are non-Latin and every letter VK sits at its US position", "[text-input]")
{
    const ScopedLayout us(L"00000409", 0x0409);
    if (!us.Ok()) SKIP("the US layout could not be loaded");
    const ScopedLayout ru(L"00000419", 0x0419);
    const ScopedLayout el(L"00000408", 0x0408);
    for (const ScopedLayout* l : { &ru, &el })
    {
        if (!l->Ok()) { WARN("a non-Latin layout could not be loaded"); continue; }
        CHECK_FALSE(QueryKeyboardLayoutFacts(l->Id()).lettersLatin);
        for (std::uint32_t vk = 'A'; vk <= 'Z'; ++vk)
        {
            INFO("VK " << static_cast<char>(vk));
            const std::uint32_t scan = ScancodeForVirtualKey(vk, l->Id());
            CHECK(scan == ScancodeForVirtualKey(vk, us.Id()));                       // the VK letter == the QWERTY position...
            CHECK(LatinLetterForScancode(scan, l->Id()) == static_cast<char>('a' + (vk - 'A')));   // ...and reads back as that letter
        }
    }
}
#endif   // _WIN32

// Portable (no Win32): the EditorActions routes on a simulated non-Latin layout.
TEST_CASE("keyboard layout: on a non-Latin layout Ctrl+V reaches a Labelled chord on both routes", "[text-input]")
{
    struct Cyrillic final : Arcane::KeyLayout   // the letter scancodes produce U+0430.. (no Latin letter anywhere)
    {
        std::int32_t KeycodeFor(std::uint32_t sc) const override
        { return (sc >= 4 && sc <= 29) ? 0x430 + static_cast<std::int32_t>(sc - 4) : Arcane::QwertyKeyLayout().KeycodeFor(sc); }
        std::uint32_t ScancodeFor(std::int32_t kc) const override
        { for (std::uint32_t sc = 1; sc < 512; ++sc) if (KeycodeFor(sc) == kc) return sc; return 0; }
        std::string KeyName(std::int32_t kc) const override { return Arcane::QwertyKeyLayout().KeyName(kc); }
    } cyrillic;

    Arcane::CVarRegistry reg;
    EditorActions actions(reg);
    actions.Register({ "t.paste", "Paste", ActionContext::Global, "Ctrl+V" });
    SetActiveKeyLayout(&cyrillic);

    // The SDL-snapshot route: the V key's scancode, a Cyrillic keycode -> FallbackApplies.
    Arcane::InputSnapshot snap;
    snap.SetScancode(Arcane::Keys::kScanLCtrl);
    snap.SetScancode(Arcane::Keys::ScanLetter('V'));
    snap.AddKeycode(static_cast<std::uint32_t>(cyrillic.KeycodeFor(Arcane::Keys::ScanLetter('V'))));
    Arcane::InputSnapshot none;
    ActionFrameInput in;
    in.snap = &none;
    in.dt = 1.0 / 60.0;
    actions.BeginFrame(in);
    in.snap = &snap;
    actions.BeginFrame(in);
    CHECK(actions.Pressed("t.paste"));

    // The ImGui route: SDL3's latin_letters keycode option makes the key EVENT carry SDLK_V,
    // which imgui_impl_sdl3 maps to ImGuiKey_V -- simulated here as that key event.
    ImGuiContext* prev = ImGui::GetCurrentContext();
    ImGuiContext* ctx = ImGui::CreateContext();
    ImGui::SetCurrentContext(ctx);
    ImGuiIO& io = ImGui::GetIO();
    io.DisplaySize = ImVec2(800, 600);
    io.IniFilename = nullptr;
    unsigned char* px = nullptr;
    int w = 0, h = 0;
    io.Fonts->GetTexDataAsRGBA32(&px, &w, &h);
    bool fired = false;
    const auto frame = [&] { io.DeltaTime = 1.0f / 60.0f; ImGui::NewFrame(); fired = actions.PressedInWindow("t.paste"); ImGui::Render(); };
    frame();
    io.AddKeyEvent(ImGuiMod_Ctrl, true);
    io.AddKeyEvent(ImGuiKey_V, true);
    frame();
    frame();   // the trickled queue may need a second frame for the second event
    CHECK(fired);
    ImGui::DestroyContext(ctx);
    ImGui::SetCurrentContext(prev);
    SetActiveKeyLayout(nullptr);
}
