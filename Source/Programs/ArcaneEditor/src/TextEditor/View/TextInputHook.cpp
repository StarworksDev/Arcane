#include "TextEditor/View/TextInputHook.hpp"

#include <Arcane/Platform/WindowsMessageHooks.hpp>

#ifdef _WIN32   // R3-10: the Win32 half; off Windows the hook is a no-op (the #else blocks below)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <imm.h>
#pragma comment(lib, "imm32.lib")   // ImmGetContext / ImmReleaseContext / ImmAssociateContextEx
#endif

#include <optional>
#include <utility>

namespace Arcane::Editor
{
#ifdef _WIN32
    namespace
    {
        bool WindowHasInputContext(HWND hwnd)
        {
            const HIMC himc = ::ImmGetContext(hwnd);
            if (!himc)
                return false;
            ::ImmReleaseContext(hwnd, himc);
            return true;
        }

        // ImmAssociateContextEx(hwnd, nullptr, 0) leaves the window with NO input
        // context: the IME cannot compose there at all. IACE_DEFAULT gives the
        // window's default context back.
        void AssociateIme(void* window, bool allowed)
        {
            const HWND hwnd = static_cast<HWND>(window);
            if (!hwnd || !::IsWindow(hwnd))
                return;
            ::ImmAssociateContextEx(hwnd, nullptr, allowed ? IACE_DEFAULT : 0);
        }

        // ToUnicodeEx WITHOUT the keep-state flag on Space consumes a pending
        // dead key (it returns the spacing accent), so the next keystroke is
        // translated on its own.
        void ConsumeDeadKeyState(std::uintptr_t layout)
        {
            const HKL hkl = reinterpret_cast<HKL>(layout);
            const BYTE state[256] = {};
            wchar_t buf[8] = {};
            const UINT scan = ::MapVirtualKeyExW(VK_SPACE, MAPVK_VK_TO_VSC, hkl);
            (void)::ToUnicodeEx(VK_SPACE, scan, state, buf, 8, 0, hkl);
        }

        std::optional<TextNamedKey> NamedKeyForVirtualKey(WPARAM vk)
        {
            switch (vk)
            {
            case VK_LEFT:   return TextNamedKey::Left;
            case VK_RIGHT:  return TextNamedKey::Right;
            case VK_UP:     return TextNamedKey::Up;
            case VK_DOWN:   return TextNamedKey::Down;
            case VK_HOME:   return TextNamedKey::Home;
            case VK_END:    return TextNamedKey::End;
            case VK_PRIOR:  return TextNamedKey::PageUp;
            case VK_NEXT:   return TextNamedKey::PageDown;
            case VK_BACK:   return TextNamedKey::Backspace;
            case VK_DELETE: return TextNamedKey::Delete;
            case VK_RETURN: return TextNamedKey::Enter;
            case VK_TAB:    return TextNamedKey::Tab;
            case VK_ESCAPE: return TextNamedKey::Escape;
            case VK_INSERT: return TextNamedKey::Insert;
            default:        return std::nullopt;
            }
        }
    }
#endif   // _WIN32

    TextInputHook& TextInputHook::Get()
    {
        static TextInputHook hook;
        return hook;
    }

    TextInputHook::~TextInputHook()
    {
        SetImeAllowed(true);   // a context this hook took away goes back first (no-op when allowed)
        Uninstall();           // then leave the chain: nothing calls Thunk with a dead `this`
    }

    void TextInputHook::Install()
    {
        if (m_installed)
            return;
        RefreshLayout(ActiveKeyboardLayout());
        Arcane::AddWindowsMessageHook(&TextInputHook::Thunk, this);
        m_installed = true;
    }

    void TextInputHook::Uninstall()
    {
        if (!m_installed)
            return;
        Arcane::RemoveWindowsMessageHook(&TextInputHook::Thunk, this);
        m_installed = false;
    }

    void TextInputHook::RefreshLayout(std::uintptr_t layout)
    {
        m_layout = QueryKeyboardLayoutFacts(layout);
    }

    std::vector<TextInputEvent> TextInputHook::TakeCommandModeEvents()
    {
        return std::exchange(m_events, std::vector<TextInputEvent>{});
    }

    void TextInputHook::DiscardUntakenEvents()
    {
        m_events.clear();
        m_highSurrogate = 0;
    }

#ifdef _WIN32
    void* TextInputHook::FocusedWindow() const
    {
        if (const HWND focus = ::GetFocus())
            return focus;
        return m_lastKeyWindow;
    }

    void TextInputHook::TakeImeFrom(void* window)
    {
        if (!window)
            return;
        if (window != m_imeWindow)
        {
            AssociateIme(m_imeWindow, true);   // focus moved: the window we left gets its IME back
            m_imeWindow = window;
        }
        if (WindowHasInputContext(static_cast<HWND>(window)))
            AssociateIme(window, false);       // first time, or SDL_StartTextInput gave it back
    }

    void TextInputHook::SetImeAllowed(bool allowed)
    {
        if (allowed == m_imeAllowed)
            return;   // only a state change touches the input context here
        m_imeAllowed = allowed;
        if (allowed)
        {
            AssociateIme(m_imeWindow, true);
            m_imeWindow = nullptr;
        }
        else
            TakeImeFrom(FocusedWindow());   // at once: TE5a-22 calls this before the next key
    }

    void TextInputHook::PollFrame(void* hwnd)
    {
        const std::uintptr_t active = ActiveKeyboardLayout();
        if (active != m_layout.layout)
            RefreshLayout(active);         // WM_INPUTLANGCHANGE is sent, never seen: poll (finding 2.1)
        if (!m_imeAllowed)
            TakeImeFrom(hwnd ? hwnd : FocusedWindow());   // undo SDL's re-association every frame (finding 2.2)
    }

    bool TextInputHook::OwnsStream() const noexcept
    {
        return m_installed && m_commandMode;   // fix round 1: the MODE decides, not this frame's recordings
    }
#else   // !_WIN32 (R3-10): no IMM, no SDL Windows hook -- the flags are kept, nothing else happens
    bool TextInputHook::OwnsStream() const noexcept { return false; }   // nothing reaches the hook: ImGui stays the source
    void* TextInputHook::FocusedWindow() const { return nullptr; }
    void TextInputHook::TakeImeFrom(void*) {}
    void TextInputHook::SetImeAllowed(bool allowed) { m_imeAllowed = allowed; }
    void TextInputHook::PollFrame(void*) {}
#endif   // _WIN32

    void TextInputHook::Record(TextInputEvent event)
    {
        event.seq = NextTextInputSeq();
        event.fromCommandHook = true;
        m_events.push_back(event);
    }

    void TextInputHook::RecordUtf16(char16_t unit)
    {
        TextInputEvent e;
        e.kind = TextInputEventKind::Char;
        if (unit >= 0xD800 && unit <= 0xDBFF)
        {
            m_highSurrogate = unit;   // waits for its low half
            return;
        }
        if (unit >= 0xDC00 && unit <= 0xDFFF)
        {
            e.ch = m_highSurrogate != 0
                ? 0x10000 + ((static_cast<char32_t>(m_highSurrogate) - 0xD800) << 10) + (static_cast<char32_t>(unit) - 0xDC00)
                : char32_t{ 0xFFFD };   // a lone low half
            m_highSurrogate = 0;
            Record(e);
            return;
        }
        m_highSurrogate = 0;
        e.ch = unit;
        Record(e);
    }

    bool TextInputHook::Thunk(void* user, void* msg)
    {
        return static_cast<TextInputHook*>(user)->OnMessage(msg);
    }

#ifndef _WIN32
    bool TextInputHook::OnMessage(void*) { return true; }   // R3-10: nothing to hook off Windows
#else
    bool TextInputHook::OnMessage(void* msgPtr)
    {
        const MSG& msg = *static_cast<const MSG*>(msgPtr);
        switch (msg.message)
        {
        case WM_KEYDOWN:
        case WM_SYSKEYDOWN:
            if (msg.hwnd)
                m_lastKeyWindow = msg.hwnd;
            if (m_commandMode)
            {
                // GetKeyState answers as of the message just retrieved.
                const bool ctrl = ::GetKeyState(VK_CONTROL) < 0;
                const bool shift = ::GetKeyState(VK_SHIFT) < 0;
                const bool alt = ::GetKeyState(VK_MENU) < 0;
                if (const std::optional<TextNamedKey> named = NamedKeyForVirtualKey(msg.wParam))
                {
                    TextInputEvent e;
                    e.kind = TextInputEventKind::Key;
                    e.key = TextKeyPress{ *named, ctrl, shift, alt };
                    Record(e);
                }
                else if ((ctrl || alt) && !(m_layout.hasAltGr && ::GetKeyState(VK_RMENU) < 0))   // AltGr is text, never a chord
                    if (const std::optional<char32_t> key = ChordKeyCharForVirtualKey(static_cast<std::uintptr_t>(msg.wParam)))
                    {
                        TextInputEvent e;   // rev-2 A12: the chord at its place in the stream
                        e.kind = TextInputEventKind::Key;
                        e.key = TextKeyPress{ TextNamedKey::Chord, ctrl, shift, alt, *key };
                        Record(e);
                    }
            }
            return true;   // SDL still updates its key state and the chords
        case WM_CHAR:
            if (m_commandMode)
                RecordUtf16(static_cast<char16_t>(msg.wParam));
            return true;
        case WM_DEADCHAR:
            if (!m_commandMode)
                return true;   // text-entry modes: composition is left alone
            {
                TextInputEvent e;
                e.kind = TextInputEventKind::Char;
                e.ch = static_cast<char32_t>(msg.wParam);
                Record(e);
            }
            ConsumeDeadKeyState(m_layout.layout != 0 ? m_layout.layout : ActiveKeyboardLayout());
            return false;   // swallowed: nothing composes with the next key
        default:
            return true;
        }
    }
#endif   // _WIN32
}
