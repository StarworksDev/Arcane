#include "TextEditor/View/TextKeyboardLayout.hpp"

#include <Arcane/Core/Constant.hpp>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#pragma comment(lib, "user32.lib")   // ToUnicodeEx / VkKeyScanExW / MapVirtualKeyExW / GetKeyboardLayout

namespace Arcane::Editor
{
    namespace
    {
        ARC_CONSTANT("Win32 vocabulary: ToUnicodeEx flag bit 2 -- do not change the keyboard state (Windows 10 1607+)")
        constexpr UINT kToUnicodeKeepState = 0x4;
        ARC_CONSTANT("Win32 vocabulary: the 'down' bit of a GetKeyboardState byte")
        constexpr BYTE kKeyDown = 0x80;

        HKL AsHkl(std::uintptr_t v) { return reinterpret_cast<HKL>(v); }

        // Keys whose AltGr layer can carry characters: digits, letters, the OEM
        // punctuation keys and the ISO 102nd key.
        bool CandidateKey(UINT vk)
        {
            return (vk >= '0' && vk <= '9') || (vk >= 'A' && vk <= 'Z') || (vk >= VK_OEM_1 && vk <= VK_OEM_3)
                || (vk >= VK_OEM_4 && vk <= VK_OEM_8) || vk == VK_OEM_102;
        }

        int Translate(UINT vk, const BYTE* state, HKL hkl, wchar_t* buf, int cap)
        {
            const UINT scan = ::MapVirtualKeyExW(vk, MAPVK_VK_TO_VSC, hkl);
            return ::ToUnicodeEx(vk, scan, state, buf, cap, kToUnicodeKeepState, hkl);
        }
    }

    std::uintptr_t ActiveKeyboardLayout()
    {
        return reinterpret_cast<std::uintptr_t>(::GetKeyboardLayout(0));
    }

    KeyboardLayoutFacts QueryKeyboardLayoutFacts(std::uintptr_t layout)
    {
        KeyboardLayoutFacts f;
        f.layout = layout;
        const HKL hkl = AsHkl(layout);
        BYTE altGr[256] = {};
        altGr[VK_CONTROL] = altGr[VK_LCONTROL] = altGr[VK_MENU] = altGr[VK_RMENU] = kKeyDown;
        const BYTE none[256] = {};
        wchar_t buf[8] = {};
        for (UINT vk = 0; vk < 256 && !f.hasAltGr; ++vk)
        {
            if (!CandidateKey(vk))
                continue;
            const int n = Translate(vk, altGr, hkl, buf, 8);
            if (n < 0 || (n > 0 && buf[0] >= 0x20))   // a dead key or a printable character on the AltGr layer
                f.hasAltGr = true;
        }
        int latin = 0;
        for (UINT vk = 'A'; vk <= 'Z'; ++vk)
        {
            const int n = Translate(vk, none, hkl, buf, 8);
            if (n == 1 && ((buf[0] >= L'a' && buf[0] <= L'z') || (buf[0] >= L'A' && buf[0] <= L'Z')))
                ++latin;
        }
        f.lettersLatin = latin == 26;
        return f;
    }

    char LatinLetterForScancode(std::uint32_t pcScancode, std::uintptr_t layout)
    {
        const UINT vk = ::MapVirtualKeyExW(pcScancode, MAPVK_VSC_TO_VK_EX, AsHkl(layout));
        return (vk >= 'A' && vk <= 'Z') ? static_cast<char>('a' + (vk - 'A')) : '\0';
    }

    std::uint32_t ScancodeForVirtualKey(std::uint32_t vk, std::uintptr_t layout)
    {
        return ::MapVirtualKeyExW(vk, MAPVK_VK_TO_VSC, AsHkl(layout));
    }

    bool IsDeadKey(std::uint32_t vk, std::uintptr_t layout)
    {
        const BYTE none[256] = {};
        wchar_t buf[8] = {};
        return Translate(vk, none, AsHkl(layout), buf, 8) < 0;
    }

    std::optional<KeyForChar> KeyForCharacter(char16_t ch, std::uintptr_t layout)
    {
        const SHORT r = ::VkKeyScanExW(static_cast<WCHAR>(ch), AsHkl(layout));
        if (r == -1)
            return std::nullopt;
        const BYTE mods = HIBYTE(r);
        KeyForChar k;
        k.vk = LOBYTE(r);
        k.shift = (mods & 1) != 0;
        k.ctrl = (mods & 2) != 0;
        k.alt = (mods & 4) != 0;
        return k;
    }
}
#else   // !_WIN32 (R3-10): no layout API off Windows; US defaults (POSIX queries are an owed follow-up)
namespace Arcane::Editor
{
    std::uintptr_t ActiveKeyboardLayout() { return 0; }
    KeyboardLayoutFacts QueryKeyboardLayoutFacts(std::uintptr_t layout) { return KeyboardLayoutFacts{ layout, false, true }; }
    char LatinLetterForScancode(std::uint32_t, std::uintptr_t) { return '\0'; }
    std::uint32_t ScancodeForVirtualKey(std::uint32_t, std::uintptr_t) { return 0; }
    bool IsDeadKey(std::uint32_t, std::uintptr_t) { return false; }
    std::optional<KeyForChar> KeyForCharacter(char16_t, std::uintptr_t) { return std::nullopt; }
}
#endif   // _WIN32
