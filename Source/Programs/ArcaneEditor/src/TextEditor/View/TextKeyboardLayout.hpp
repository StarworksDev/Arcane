#pragma once

// The keyboard layout's own answers (text editor spec s5.5): whether it HAS
// AltGr, whether its letter keys are Latin, which keys are dead -- asked of
// the layout with ToUnicodeEx / VkKeyScanExW / MapVirtualKeyExW, never inferred
// from event timing. Layouts are HKLs passed as integers so no <windows.h>
// leaks out. ToUnicodeEx is always called with flag 0x4 (keyboard state
// unchanged, Windows 10 1607+), so asking never disturbs a pending dead key.

#include <cstdint>
#include <optional>

namespace Arcane::Editor
{
    struct KeyboardLayoutFacts
    {
        std::uintptr_t layout = 0;    // the HKL these describe
        bool hasAltGr = false;        // a key's Ctrl+Alt (AltGr) layer produces a character or a dead key
        bool lettersLatin = true;     // VK 'A'..'Z' all produce Latin letters unshifted
    };

    [[nodiscard]] std::uintptr_t ActiveKeyboardLayout();                        // GetKeyboardLayout(0)
    [[nodiscard]] KeyboardLayoutFacts QueryKeyboardLayoutFacts(std::uintptr_t layout);
    // 'a'..'z' when the key at PC scancode `pcScancode` has a letter VK on `layout`
    // (the Windows convention for Ctrl+letter chords), else 0.
    [[nodiscard]] char LatinLetterForScancode(std::uint32_t pcScancode, std::uintptr_t layout);
    [[nodiscard]] std::uint32_t ScancodeForVirtualKey(std::uint32_t vk, std::uintptr_t layout);
    [[nodiscard]] bool IsDeadKey(std::uint32_t vk, std::uintptr_t layout);

    struct KeyForChar
    {
        std::uint32_t vk = 0;
        bool shift = false, ctrl = false, alt = false;
    };
    [[nodiscard]] std::optional<KeyForChar> KeyForCharacter(char16_t ch, std::uintptr_t layout);   // VkKeyScanExW
}
