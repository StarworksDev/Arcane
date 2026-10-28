#pragma once

// The text editor's hook on SDL's Windows message hook (spec s5.5, D-R1),
// chained through Arcane::AddWindowsMessageHook (TE2-8). Its jobs:
//  - COMMAND MODE (vim Normal / Visual / operator-pending -- TE5a-22 sets it):
//    the hook owns the keyboard stream. It records named keys and Ctrl/Alt
//    chords (WM_KEYDOWN / WM_SYSKEYDOWN; a chord as TextNamedKey::Chord, rev-2
//    A12) and characters (WM_CHAR) in message order, stamped from
//    NextTextInputSeq(); WM_DEADCHAR becomes the bare symbol, the layout's
//    dead-key state is consumed and the message swallowed, so `"a` on
//    US-International selects register a instead of composing a-umlaut. In the
//    text-entry modes it records nothing and composition works normally.
//  - The LAYOUT and the IME are POLLED by PollFrame, never learnt from
//    messages: WM_INPUTLANGCHANGE and WM_SETFOCUS are SENT to the window
//    procedure and never pass SDL's hook (finding 2.1).
//  - The IME-allowed flag TE5a-22 sets (spec s5.1, s5.5). Disallowing TRULY
//    disables the IME: the focused window's input context is taken away
//    (ImmAssociateContextEx(hwnd, nullptr, 0)), at once and again by every
//    PollFrame (SDL3's SDL_StartTextInput re-associates it from
//    Platform_SetImeDataFn), so a Japanese/Chinese IME never turns vim Normal
//    mode's `j` into a composition; allowing restores the default context
//    (IACE_DEFAULT). The view additionally maps the flag to WantVisible.

#include "TextEditor/View/TextInput.hpp"
#include "TextEditor/View/TextKeyboardLayout.hpp"

#include <cstdint>
#include <vector>

namespace Arcane::Editor
{
    class TextInputHook
    {
    public:
        static TextInputHook& Get();   // the editor's instance (EditorApp installs it at boot)

        TextInputHook() = default;
        // Fix round 1: gives a taken IME context back and leaves the message-hook
        // chain, so no hook (a test's, or one torn down early) outlives its object.
        ~TextInputHook();
        TextInputHook(const TextInputHook&) = delete;
        TextInputHook& operator=(const TextInputHook&) = delete;

        void Install();                // registers the chained hook + queries the active layout; idempotent
        void Uninstall();              // idempotent (EditorApp::Shutdown, the destructor)
        [[nodiscard]] bool Installed() const noexcept { return m_installed; }

        void SetCommandMode(bool on) noexcept { m_commandMode = on; }
        [[nodiscard]] bool CommandMode() const noexcept { return m_commandMode; }
        // Fix round 1: true when the hook's events ARE the keyboard stream --
        // command mode on a Win32 hook that is installed (off Windows nothing
        // reaches the hook, so always false). The view passes it to
        // ReadImGuiTextInput every frame, whether or not the hook recorded anything.
        [[nodiscard]] bool OwnsStream() const noexcept;
        // On a state change: false takes the focused window's IME context away at
        // once (PollFrame keeps it away); true gives the default context back.
        void SetImeAllowed(bool allowed);
        [[nodiscard]] bool ImeAllowed() const noexcept { return m_imeAllowed; }

        [[nodiscard]] const KeyboardLayoutFacts& Layout() const noexcept { return m_layout; }
        void RefreshLayout(std::uintptr_t layout);

        // Once per frame, after ImGui's Platform_SetImeDataFn ran (EditorApp, right
        // before the pump) and at the start of the view's input step: re-reads
        // GetKeyboardLayout(0) (RefreshLayout on a change) and, while the IME is
        // disallowed, takes the context away from `hwnd` -- or GetFocus(), or the
        // window of the last posted key message, when `hwnd` is null.
        void PollFrame(void* hwnd);

        // The command-mode events recorded since the last take, in message order.
        [[nodiscard]] std::vector<TextInputEvent> TakeCommandModeEvents();
        // Drops what no text view took (EditorApp, before each pump): keystrokes
        // typed while no text view owned the keyboard never replay later.
        void DiscardUntakenEvents();

        // The hook body. `msg` is a MSG*; false swallows it. Public for tests.
        bool OnMessage(void* msg);

    private:
        static bool Thunk(void* user, void* msg);
        void Record(TextInputEvent event);
        void RecordUtf16(char16_t unit);
        void TakeImeFrom(void* hwnd);
        [[nodiscard]] void* FocusedWindow() const;

        KeyboardLayoutFacts         m_layout;
        std::vector<TextInputEvent> m_events;
        void*                       m_imeWindow = nullptr;       // the window whose context we took away
        void*                       m_lastKeyWindow = nullptr;   // hwnd of the last posted WM_KEYDOWN / WM_SYSKEYDOWN
        char16_t                    m_highSurrogate = 0;
        bool                        m_installed = false;
        bool                        m_commandMode = false;
        bool                        m_imeAllowed = true;
    };
}
