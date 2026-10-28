// Text editor TE2-10 (spec s5.5, D-R1): ONE ordered keyboard stream. Named keys,
// Ctrl/Alt chords (TextNamedKey::Chord, rev-2 A12) and characters come through
// here, in arrival order, each with a seq. Control characters drop (except Tab/Enter, never twice), AltGr makes a
// key event text instead of a chord, ImGui's queue is read once in order, and
// in command mode the hook owns the stream and turns WM_DEADCHAR into the bare
// symbol. The layout and the IME are POLLED (WM_INPUTLANGCHANGE / WM_SETFOCUS
// are sent messages the chain never sees) -- tested through the real queue.
#include <catch2/catch_test_macros.hpp>

#include <Arcane/Text/Core/Utf8.hpp>
#include "TextEditor/View/TextInput.hpp"
#include "TextEditor/View/TextInputHook.hpp"

#include <Arcane/Platform/WindowsMessageHooks.hpp>

#include <imgui.h>

#if defined(_WIN32)   // R3-10: the hook cases drive the real Win32 queue
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <imm.h>
#pragma comment(lib, "imm32.lib")   // ImmGetContext / ImmCreateContext / ImmAssociateContext(Ex)
#endif

#include <algorithm>
#include <optional>
#include <string>
#include <utility>
#include <vector>

using namespace Arcane::Editor;

namespace
{
    TextInputEvent Ch(char32_t c)
    {
        TextInputEvent e;
        e.seq = NextTextInputSeq();
        e.kind = TextInputEventKind::Char;
        e.ch = c;
        return e;
    }

    TextInputEvent Key(TextNamedKey k, bool ctrl = false, bool shift = false, bool alt = false)
    {
        TextInputEvent e;
        e.seq = NextTextInputSeq();
        e.kind = TextInputEventKind::Key;
        e.key = TextKeyPress{ k, ctrl, shift, alt };
        return e;
    }

    // A Ctrl/Alt chord on the key `c` names (rev-2 A12).
    TextInputEvent Chord(char32_t c, bool ctrl, bool alt = false, bool shift = false)
    {
        TextInputEvent e = Key(TextNamedKey::Chord, ctrl, shift, alt);
        e.key.chordChar = c;
        return e;
    }

    // The frame as one string, in stream order: characters as UTF-8, keys as <Name>,
    // chords as <C-r> / <A-x> / <C-S-k> (modifiers, then the key).
    std::string Shape(const std::vector<TextInputEvent>& events)
    {
        static const char* const kNames[] = { "Left", "Right", "Up", "Down", "Home", "End", "PageUp", "PageDown",
                                              "Backspace", "Delete", "Enter", "Tab", "Escape", "Insert", "Chord" };
        std::string s;
        for (const TextInputEvent& e : events)
        {
            if (e.kind == TextInputEventKind::Char)
                Arcane::Text::Utf8::Append(s, e.ch);
            else if (e.key.chordChar != 0)
            {
                s += "<";
                if (e.key.ctrl) s += "C-";
                if (e.key.alt) s += "A-";
                if (e.key.shift) s += "S-";
                Arcane::Text::Utf8::Append(s, e.key.chordChar);
                s += ">";
            }
            else
                s += std::string("<") + kNames[static_cast<int>(e.key.key)] + ">";
        }
        return s;
    }

#if defined(_WIN32)
    // The calling thread's key state with Ctrl held, for the hook's GetKeyState
    // (SetKeyboardState changes this thread's state only); restored on exit.
    class ScopedCtrlHeld
    {
    public:
        ScopedCtrlHeld()
        {
            ::GetKeyboardState(m_saved);
            BYTE held[256];
            std::copy(std::begin(m_saved), std::end(m_saved), std::begin(held));
            held[VK_CONTROL] = 0x80;
            held[VK_LCONTROL] = 0x80;
            ::SetKeyboardState(held);
        }
        ~ScopedCtrlHeld() { ::SetKeyboardState(m_saved); }
        ScopedCtrlHeld(const ScopedCtrlHeld&) = delete;
        ScopedCtrlHeld& operator=(const ScopedCtrlHeld&) = delete;
    private:
        BYTE m_saved[256] = {};
    };

    // Runs `f` on scope exit, a failed REQUIRE included (fix round 1).
    template <class F>
    class ScopeExit
    {
    public:
        explicit ScopeExit(F f) : m_f(std::move(f)) {}
        ~ScopeExit() { m_f(); }
        ScopeExit(const ScopeExit&) = delete;
        ScopeExit& operator=(const ScopeExit&) = delete;
    private:
        F m_f;
    };
#endif   // _WIN32

    std::string TextOf(const TextInputFrame& f)
    {
        std::string s;
        for (const TextInputEvent& e : f.events)
            if (e.kind == TextInputEventKind::Char)
                Arcane::Text::Utf8::Append(s, e.ch);
        return s;
    }

    std::size_t KeyCount(const TextInputFrame& f)
    {
        return static_cast<std::size_t>(std::count_if(f.events.begin(), f.events.end(),
            [](const TextInputEvent& e) { return e.kind == TextInputEventKind::Key; }));
    }

    struct ImGuiHarness
    {
        ImGuiContext* prev = ImGui::GetCurrentContext();
        ImGuiContext* ctx = ImGui::CreateContext();
        ImGuiHarness()
        {
            ImGui::SetCurrentContext(ctx);
            ImGuiIO& io = ImGui::GetIO();
            io.DisplaySize = ImVec2(800, 600);
            io.IniFilename = nullptr;
            unsigned char* px = nullptr;
            int w = 0, h = 0;
            io.Fonts->GetTexDataAsRGBA32(&px, &w, &h);
        }
        ~ImGuiHarness()
        {
            ImGui::DestroyContext(ctx);
            ImGui::SetCurrentContext(prev);
        }
        // One frame: NewFrame, read the stream, Render.
        RawTextInput Read(std::vector<TextInputEvent> commandModeEvents = {}, bool hookOwnsStream = false)
        {
            ImGui::GetIO().DeltaTime = 1.0f / 60.0f;
            ImGui::NewFrame();
            RawTextInput r = ReadImGuiTextInput(false, std::move(commandModeEvents), hookOwnsStream);
            ImGui::Render();
            return r;
        }
    };

#if defined(_WIN32)
    bool HasInputContext(HWND hwnd)
    {
        const HIMC himc = ::ImmGetContext(hwnd);
        if (!himc)
            return false;
        ::ImmReleaseContext(hwnd, himc);
        return true;
    }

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
            m_ok = m_hkl && LOWORD(reinterpret_cast<UINT_PTR>(m_hkl)) == expectedLanguage;
        }
        ~ScopedLayout() { if (m_loadedHere) ::UnloadKeyboardLayout(m_hkl); }
        ScopedLayout(const ScopedLayout&) = delete;
        ScopedLayout& operator=(const ScopedLayout&) = delete;
        [[nodiscard]] bool Ok() const { return m_ok; }
        [[nodiscard]] std::uintptr_t Id() const { return reinterpret_cast<std::uintptr_t>(m_hkl); }
    private:
        HKL  m_hkl = nullptr;
        bool m_loadedHere = false;
        bool m_ok = false;
    };

    // The thread's active layout, restored on scope exit (ActivateKeyboardLayout
    // without KLF_SETFORPROCESS changes this thread only).
    class ScopedActiveLayout
    {
    public:
        explicit ScopedActiveLayout(std::uintptr_t layout)
            : m_previous(::ActivateKeyboardLayout(reinterpret_cast<HKL>(layout), 0)) {}
        ~ScopedActiveLayout() { if (m_previous) ::ActivateKeyboardLayout(m_previous, 0); }
        ScopedActiveLayout(const ScopedActiveLayout&) = delete;
        ScopedActiveLayout& operator=(const ScopedActiveLayout&) = delete;
    private:
        HKL m_previous = nullptr;
    };

    // A hidden window whose procedure counts what reaches it.
    struct WindowProbe
    {
        int chars = 0;          // WM_CHAR dispatched to the window
        int compositions = 0;   // WM_IME_STARTCOMPOSITION / WM_IME_COMPOSITION
    };

    LRESULT CALLBACK ProbeProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
    {
        if (auto* probe = reinterpret_cast<WindowProbe*>(::GetWindowLongPtrW(hwnd, GWLP_USERDATA)))
        {
            if (msg == WM_CHAR) ++probe->chars;
            if (msg == WM_IME_STARTCOMPOSITION || msg == WM_IME_COMPOSITION) ++probe->compositions;
        }
        return ::DefWindowProcW(hwnd, msg, wParam, lParam);
    }

    class ProbeWindow
    {
    public:
        ProbeWindow()
        {
            static const ATOM kClass = []
            {
                WNDCLASSW wc{};
                wc.lpfnWndProc = &ProbeProc;
                wc.hInstance = ::GetModuleHandleW(nullptr);
                wc.lpszClassName = L"ArcaneTextInputProbe";
                return ::RegisterClassW(&wc);
            }();
            m_hwnd = ::CreateWindowExW(0, reinterpret_cast<LPCWSTR>(static_cast<ULONG_PTR>(kClass)), L"text-input-probe",
                                       WS_OVERLAPPED, 0, 0, 64, 64, nullptr, nullptr, ::GetModuleHandleW(nullptr), nullptr);
            if (m_hwnd)
                ::SetWindowLongPtrW(m_hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(&m_probe));
        }
        ~ProbeWindow() { if (m_hwnd) ::DestroyWindow(m_hwnd); }
        ProbeWindow(const ProbeWindow&) = delete;
        ProbeWindow& operator=(const ProbeWindow&) = delete;
        [[nodiscard]] HWND Get() const { return m_hwnd; }
        [[nodiscard]] const WindowProbe& Probe() const { return m_probe; }
    private:
        HWND        m_hwnd = nullptr;
        WindowProbe m_probe;
    };

    // SDL3's WIN_PumpEvents, message for message: the chained hook first (false
    // swallows), then TranslateMessage + DispatchMessage.
    void PumpLikeSdl(HWND hwnd)
    {
        MSG msg{};
        while (::PeekMessageW(&msg, hwnd, 0, 0, PM_REMOVE))
        {
            if (!Arcane::RunWindowsMessageHooks(&msg))
                continue;
            ::TranslateMessage(&msg);
            ::DispatchMessageW(&msg);
        }
    }

    // A key press through the real queue: PostMessage, then the pump. Only the
    // WM_KEYDOWN is posted; TranslateMessage posts its WM_CHAR, which the same
    // pump delivers (posting a WM_CHAR as well would deliver the character twice).
    void PostKey(HWND hwnd, UINT vk)
    {
        const UINT scan = ::MapVirtualKeyW(vk, MAPVK_VK_TO_VSC);
        ::PostMessageW(hwnd, WM_KEYDOWN, vk, static_cast<LPARAM>(1u | (scan << 16)));
        PumpLikeSdl(hwnd);
    }
#endif   // _WIN32
}

TEST_CASE("text input: control characters drop except Tab and Enter, never twice with the named key", "[text-input]")
{
    RawTextInput raw;
    raw.events = { Ch(U'a'), Ch(0x01), Ch(0x16), Ch(U'b'), Ch(0x7F), Ch(U'\t'), Ch(U'c'), Ch(U'\r'), Ch(0x00), Ch(U'\n') };
    TextInputFrame f = BuildTextInputFrame(raw);
    CHECK(TextOf(f) == "ab\tc\n\n");                         // Ctrl+A / Ctrl+V's 0x01 / 0x16, DEL and NUL gone; CR -> LF

    raw.events.push_back(Key(TextNamedKey::Tab));
    raw.events.push_back(Key(TextNamedKey::Enter));
    f = BuildTextInputFrame(raw);
    CHECK(TextOf(f) == "abc");                               // the named keys own Tab and Enter this frame
    CHECK(Shape(f.events) == "abc<Tab><Enter>");
}

TEST_CASE("text input: AltGr is text, never a chord -- only on a layout that has AltGr", "[text-input]")
{
    RawTextInput raw;
    raw.layoutHasAltGr = true;
    raw.rightAltDown = true;
    raw.events = { Key(TextNamedKey::Up, true, false, true),   // Ctrl+Alt+Up while AltGr is held
                   Key(TextNamedKey::Left),                    // a plain arrow still moves
                   Ch(U'{') };
    TextInputFrame f = BuildTextInputFrame(raw);
    CHECK(f.altGrHeld);
    CHECK(Shape(f.events) == "<Left>{");

    raw.events.push_back(Chord(U'q', true, true));             // Ctrl+Alt+Q under AltGr: text (@ on German), never a chord
    f = BuildTextInputFrame(raw);
    CHECK(Shape(f.events) == "<Left>{");

    raw.rightAltDown = false;                                  // Left Alt + Ctrl: a real chord
    f = BuildTextInputFrame(raw);
    CHECK_FALSE(f.altGrHeld);
    CHECK(KeyCount(f) == 3u);
    CHECK(Shape(f.events) == "<Up><Left>{<C-A-q>");
    raw.events.pop_back();

    raw.rightAltDown = true;
    raw.layoutHasAltGr = false;                                // US: Right Alt is just Alt
    f = BuildTextInputFrame(raw);
    CHECK_FALSE(f.altGrHeld);
    CHECK(KeyCount(f) == 2u);
}

TEST_CASE("text input: one stream -- UTF-8 out, U+FFFD dropped, arrival order kept across kinds, merged by seq", "[text-input]")
{
    RawTextInput utf;
    utf.events = { Ch(U'\u00e9'), Ch(U'\u20ac'), Ch(U'\U0001F600') };   // encoded by Text::Utf8::Append
    CHECK(TextOf(BuildTextInputFrame(utf)) == "\xC3\xA9\xE2\x82\xAC\xF0\x9F\x98\x80");

    // 5a.17: `x<Esc>j` in one slow frame is x, then Esc, then j -- never "xj" then Esc.
    RawTextInput raw;
    raw.events = { Ch(U'x'), Key(TextNamedKey::Escape), Ch(U'j'), Ch(0xFFFD), Key(TextNamedKey::Left) };
    const TextInputFrame f = BuildTextInputFrame(raw);
    CHECK(Shape(f.events) == "x<Escape>j<Left>");
    CHECK(f.droppedUnsupported);

    // Rev-2 A12: a chord is an event at its place -- `i`, Ctrl+R, `a` is i, <C-r>, a --
    // and its control character (0x12) still drops.
    RawTextInput chord;
    chord.events = { Ch(U'i'), Chord(U'r', true), Ch(0x12), Ch(U'a') };
    CHECK(Shape(BuildTextInputFrame(chord).events) == "i<C-r>a");

    // Two sources merge by seq, whatever order the vector holds them in.
    const TextInputEvent a = Ch(U'a');
    const TextInputEvent esc = Key(TextNamedKey::Escape);
    const TextInputEvent b = Ch(U'b');
    RawTextInput mixed;
    mixed.events = { b, a, esc };
    CHECK(Shape(BuildTextInputFrame(mixed).events) == "a<Escape>b");
    CHECK(a.seq < esc.seq);
    CHECK(esc.seq < b.seq);
}

TEST_CASE("text input: ReadImGuiTextInput reads ImGui's queue in order, each event once, with the modifiers of its moment", "[text-input]")
{
    ImGuiHarness h;
    ImGuiIO& io = ImGui::GetIO();
    h.Read();
    io.AddKeyEvent(ImGuiMod_Shift, true);
    io.AddKeyEvent(ImGuiKey_LeftArrow, true);
    io.AddInputCharacter('x');
    io.AddKeyEvent(ImGuiKey_Escape, true);
    io.AddInputCharacter('j');
    const RawTextInput first = h.Read();                       // ONE frame: the trail AND the trickled tail
    CHECK(Shape(first.events) == "<Left>x<Escape>j");
    REQUIRE(first.events.size() == 4u);
    CHECK(first.events[0].key.shift);
    CHECK(first.events[2].key.shift);
    CHECK_FALSE(first.events[0].fromCommandHook);
    for (std::size_t i = 1; i < first.events.size(); ++i)
        CHECK(first.events[i - 1].seq < first.events[i].seq);
    CHECK(io.InputQueueCharacters.Size == 0);                  // drained: no other widget types it again

    CHECK(h.Read().events.empty());                            // the next frame processes the tail: nothing is read twice

    // Insert is a named key too (TE5's vim layer maps it to <Insert>).
    io.AddKeyEvent(ImGuiMod_Shift, false);
    io.AddKeyEvent(ImGuiKey_LeftArrow, false);
    io.AddKeyEvent(ImGuiKey_Escape, false);
    io.AddKeyEvent(ImGuiKey_Insert, true);
    const RawTextInput ins = h.Read();
    REQUIRE(ins.events.size() == 1u);
    CHECK(ins.events[0].key.key == TextNamedKey::Insert);
    CHECK_FALSE(ins.events[0].key.shift);

    // Rev-2 A12: a Ctrl chord is read at its place in the queue, named by its key;
    // a plain or Shift-only letter is not a chord (it arrives as a character).
    io.AddKeyEvent(ImGuiKey_Insert, false);
    io.AddInputCharacter('i');
    io.AddKeyEvent(ImGuiMod_Ctrl, true);
    io.AddKeyEvent(ImGuiKey_R, true);
    io.AddKeyEvent(ImGuiKey_R, false);
    io.AddKeyEvent(ImGuiMod_Ctrl, false);
    io.AddKeyEvent(ImGuiKey_A, true);
    io.AddInputCharacter('a');
    io.AddKeyEvent(ImGuiKey_A, false);
    const RawTextInput chords = h.Read();
    CHECK(Shape(chords.events) == "i<C-r>a");
    REQUIRE(chords.events.size() == 3u);
    CHECK(chords.events[1].kind == TextInputEventKind::Key);
    CHECK(chords.events[1].key.key == TextNamedKey::Chord);
    CHECK(chords.events[1].key.chordChar == U'r');
    CHECK(chords.events[0].seq < chords.events[1].seq);
    CHECK(chords.events[1].seq < chords.events[2].seq);
}

TEST_CASE("text input: a held key repeats at ImGui's typematic rate, the press itself counted once", "[text-input]")
{
    ImGuiHarness h;
    ImGuiIO& io = ImGui::GetIO();
    h.Read();
    io.AddKeyEvent(ImGuiKey_Backspace, true);
    int presses = 0;
    for (int frame = 0; frame < 60; ++frame)                   // one second held
        for (const TextInputEvent& e : h.Read().events)
            if (e.kind == TextInputEventKind::Key && e.key.key == TextNamedKey::Backspace)
                ++presses;
    CHECK(presses > 5);                                        // repeats after KeyRepeatDelay (0.275 s) at KeyRepeatRate (0.05 s)
    CHECK(presses < 30);                                       // ...never one per frame
    io.AddKeyEvent(ImGuiKey_Backspace, false);
    h.Read();
    CHECK(h.Read().events.empty());
}

TEST_CASE("text input: command-mode events replace ImGui's copy of the same keystrokes, which is never replayed", "[text-input]")
{
    ImGuiHarness h;
    ImGuiIO& io = ImGui::GetIO();
    h.Read();
    io.AddKeyEvent(ImGuiKey_J, true);                          // what SDL gave ImGui for the keystroke...
    io.AddInputCharacter('j');
    TextInputEvent fromHook = Ch(U'j');                        // ...and what the hook recorded for it
    fromHook.fromCommandHook = true;
    const RawTextInput r = h.Read({ fromHook });
    REQUIRE(r.events.size() == 1u);
    CHECK(r.events[0].fromCommandHook);
    CHECK(Shape(r.events) == "j");
    CHECK(h.Read().events.empty());                            // ImGui's 'j' was read past, not deferred
}

TEST_CASE("text input: while the hook owns the stream ImGui's repeats never leak in, also on frames the hook recorded nothing (fix round 1)", "[text-input]")
{
    ImGuiHarness h;
    ImGuiIO& io = ImGui::GetIO();
    h.Read();
    io.AddKeyEvent(ImGuiKey_Backspace, true);                  // a held named key...
    io.AddKeyEvent(ImGuiMod_Ctrl, true);
    io.AddKeyEvent(ImGuiKey_D, true);                          // ...and a held chord (vim's Ctrl-D)
    std::size_t leaked = 0;
    int imguiRepeatFrames = 0;
    for (int frame = 0; frame < 60; ++frame)                   // one second held in command mode; the hook recorded nothing
    {
        leaked += h.Read({}, true).events.size();
        if (ImGui::GetKeyPressedAmount(ImGuiKey_Backspace, io.KeyRepeatDelay, io.KeyRepeatRate) > 0)
            ++imguiRepeatFrames;
    }
    CHECK(imguiRepeatFrames > 5);                              // ImGui DID report the key as repeating on those frames...
    CHECK(leaked == 0u);                                       // ...and none of it (press, repeats, chord) reached the stream

    std::size_t outside = 0;                                   // control: the same held keys outside command mode repeat
    for (int frame = 0; frame < 30; ++frame)
        outside += h.Read().events.size();
    CHECK(outside > 5u);

    io.AddKeyEvent(ImGuiKey_D, false);
    io.AddKeyEvent(ImGuiMod_Ctrl, false);
    io.AddKeyEvent(ImGuiKey_Backspace, false);
    h.Read();
    CHECK(h.Read().events.empty());
}

#if defined(_WIN32)   // R3-10: every `text input hook:` case below drives Win32 messages, layouts or IMM
TEST_CASE("text input hook: in command mode the hook records keys and characters in message order; WM_DEADCHAR becomes the bare symbol", "[text-input]")
{
    TextInputHook hook;
    MSG dead{};
    dead.message = WM_DEADCHAR;
    dead.wParam = L'^';
    CHECK(hook.OnMessage(&dead));                              // text-entry mode: composition is left alone
    CHECK(hook.TakeCommandModeEvents().empty());

    hook.SetCommandMode(true);
    CHECK(hook.CommandMode());
    MSG f{};
    f.message = WM_CHAR;
    f.wParam = L'f';
    CHECK(hook.OnMessage(&f));                                 // passed on (SDL still sees it), and recorded
    dead.wParam = L'"';
    CHECK_FALSE(hook.OnMessage(&dead));                        // swallowed; the dead state is consumed
    MSG esc{};
    esc.message = WM_KEYDOWN;
    esc.wParam = VK_ESCAPE;
    CHECK(hook.OnMessage(&esc));
    MSG high{}, low{};
    high.message = low.message = WM_CHAR;
    high.wParam = 0xD83D;                                      // U+1F600 as a surrogate pair
    low.wParam = 0xDE00;
    CHECK(hook.OnMessage(&high));
    CHECK(hook.OnMessage(&low));

    {
        const ScopedCtrlHeld ctrl;                             // rev-2 A12: Ctrl+R in command mode is a chord event at its place
        MSG r{};
        r.message = WM_KEYDOWN;
        r.wParam = 'R';
        CHECK(hook.OnMessage(&r));
        MSG ctrlChar{};
        ctrlChar.message = WM_CHAR;
        ctrlChar.wParam = 0x12;                                // TranslateMessage's control character for Ctrl+R
        CHECK(hook.OnMessage(&ctrlChar));
    }

    const std::vector<TextInputEvent> ev = hook.TakeCommandModeEvents();
    REQUIRE(ev.size() == 6u);
    for (const TextInputEvent& e : ev)
        CHECK(e.fromCommandHook);
    for (std::size_t i = 1; i < ev.size(); ++i)
        CHECK(ev[i - 1].seq < ev[i].seq);
    CHECK(ev[3].ch == U'\U0001F600');                          // joined: the hook has no 16-bit limit
    CHECK(ev[4].kind == TextInputEventKind::Key);
    CHECK(ev[4].key.key == TextNamedKey::Chord);
    CHECK(ev[4].key.ctrl);
    CHECK(ev[4].key.chordChar == U'r');
    RawTextInput raw;
    raw.events = ev;
    CHECK(Shape(BuildTextInputFrame(raw).events) == "f\"<Escape>\xF0\x9F\x98\x80<C-r>");   // finding 2.3: never "\"f"; 0x12 dropped
    CHECK(hook.TakeCommandModeEvents().empty());

    hook.SetCommandMode(false);
    CHECK(hook.OnMessage(&f));
    CHECK(hook.TakeCommandModeEvents().empty());               // outside command mode ImGui's queue is the source

    hook.SetCommandMode(true);
    CHECK(hook.OnMessage(&f));
    hook.DiscardUntakenEvents();                               // no text view took them this frame
    CHECK(hook.TakeCommandModeEvents().empty());
}

TEST_CASE("text input hook: a REAL pending dead key is consumed in command mode, so the next key comes out uncomposed (finding 2.4)", "[text-input]")
{
    const ScopedLayout intl(L"00020409", 0x0409);
    if (!intl.Ok()) SKIP("the US-International layout could not be loaded");
    const HKL hkl = reinterpret_cast<HKL>(intl.Id());
    const BYTE none[256] = {};
    wchar_t buf[8] = {};
    // flags 0: the call CHANGES the thread's keyboard state, as TranslateMessage does
    const auto press = [&](UINT vk) { return ::ToUnicodeEx(vk, ::MapVirtualKeyExW(vk, MAPVK_VK_TO_VSC, hkl), none, buf, 8, 0, hkl); };

    REQUIRE(press(VK_OEM_7) < 0);                              // control: ' is dead here...
    REQUIRE(press('E') == 1);
    REQUIRE(buf[0] == L'\u00e9');                              // ...and composes with e

    TextInputHook hook;
    hook.RefreshLayout(intl.Id());
    hook.SetCommandMode(true);
    REQUIRE(press(VK_OEM_7) < 0);                              // a dead key is pending in the thread's state
    MSG dead{};
    dead.message = WM_DEADCHAR;
    dead.wParam = L'\'';
    CHECK_FALSE(hook.OnMessage(&dead));
    CHECK(press('E') == 1);
    CHECK(buf[0] == L'e');                                     // uncomposed: `'e` in vim is mark e, never U+00E9 (C3 A9)
    const std::vector<TextInputEvent> ev = hook.TakeCommandModeEvents();
    REQUIRE(ev.size() == 1u);
    CHECK(ev[0].ch == U'\'');
}

TEST_CASE("text input hook (F5): with the IME disallowed PollFrame takes the context away every frame; `j` through the real queue is a character, never a composition", "[text-input]")
{
    const ProbeWindow window;
    REQUIRE(window.Get() != nullptr);
    const bool hadDefault = HasInputContext(window.Get());
    // A Japanese IME when the system has one; either way an open context stands in for SDL3's own.
    const ScopedLayout ja(L"00000411", 0x0411);
    std::optional<ScopedActiveLayout> japanese;
    if (ja.Ok()) japanese.emplace(ja.Id()); else WARN("no Japanese layout on this system: a test input context stands in");
    TextInputHook hook;                                        // declared before the guard: the guard runs first
    const HIMC himc = ::ImmCreateContext();
    REQUIRE(himc != nullptr);
    // Fix round 1: every exit path (a failed REQUIRE included) gives the IME back,
    // leaves the chain and frees the test context.
    const ScopeExit cleanup([&]
    {
        hook.SetImeAllowed(true);
        hook.Uninstall();
        ::ImmAssociateContext(window.Get(), nullptr);
        ::ImmDestroyContext(himc);
    });
    ::ImmAssociateContext(window.Get(), himc);
    ::ImmSetOpenStatus(himc, TRUE);                            // the IME is ON, as a Japanese user leaves it
    REQUIRE(HasInputContext(window.Get()));

    hook.Install();
    hook.SetCommandMode(true);                                 // vim Normal mode (TE5a-22)...
    hook.SetImeAllowed(false);                                 // ...the IME off BEFORE the next key
    hook.PollFrame(window.Get());
    CHECK_FALSE(HasInputContext(window.Get()));

    ::ImmAssociateContext(window.Get(), himc);                 // SDL_StartTextInput re-associates (Platform_SetImeDataFn, EndFrame)
    REQUIRE(HasInputContext(window.Get()));
    hook.PollFrame(window.Get());                              // the next frame, before the pump
    CHECK_FALSE(HasInputContext(window.Get()));

    PostKey(window.Get(), 'J');                                // PostMessage -> PeekMessage -> the chain -> TranslateMessage
    const std::vector<TextInputEvent> ev = hook.TakeCommandModeEvents();
    REQUIRE(ev.size() == 1u);
    CHECK(ev[0].kind == TextInputEventKind::Char);
    CHECK(ev[0].ch == U'j');
    CHECK(ev[0].fromCommandHook);
    CHECK(window.Probe().chars == 1);
    CHECK(window.Probe().compositions == 0);

    hook.SetImeAllowed(true);                                  // Insert mode: the window's default context is back
    CHECK(HasInputContext(window.Get()) == hadDefault);
}   // `cleanup` uninstalls, disassociates and destroys the test context

TEST_CASE("text input hook: OwnsStream is command mode on an installed hook; the destructor gives the IME back and leaves the chain (fix round 1)", "[text-input]")
{
    MSG m{};
    m.message = WM_DEADCHAR;
    m.wParam = L'`';
    const ProbeWindow window;
    REQUIRE(window.Get() != nullptr);
    const bool hadDefault = HasInputContext(window.Get());
    {
        TextInputHook hook;
        CHECK_FALSE(hook.OwnsStream());
        hook.SetCommandMode(true);
        CHECK_FALSE(hook.OwnsStream());                        // not installed: no message reaches it
        hook.Install();
        CHECK(hook.OwnsStream());
        CHECK_FALSE(Arcane::RunWindowsMessageHooks(&m));       // chained, swallowing the dead key
        hook.SetCommandMode(false);
        CHECK_FALSE(hook.OwnsStream());
        hook.SetCommandMode(true);
        hook.SetImeAllowed(false);
        hook.PollFrame(window.Get());
        CHECK_FALSE(HasInputContext(window.Get()));
    }                                                          // destroyed installed, in command mode, IME taken
    CHECK(HasInputContext(window.Get()) == hadDefault);        // the destructor gave the context back...
    CHECK(Arcane::RunWindowsMessageHooks(&m));                 // ...and left the chain: nothing swallows, no dangling hook
}

TEST_CASE("text input hook: PollFrame picks up a layout switch; a SENT WM_INPUTLANGCHANGE never reaches the chain (finding 2.1)", "[text-input]")
{
    const ScopedLayout de(L"00000407", 0x0407);
    const ScopedLayout us(L"00000409", 0x0409);
    if (!de.Ok() || !us.Ok()) SKIP("the German or US layout could not be loaded");
    const ProbeWindow window;
    REQUIRE(window.Get() != nullptr);
    std::optional<ScopedActiveLayout> active;
    active.emplace(us.Id());
    TextInputHook hook;
    hook.Install();
    hook.PollFrame(window.Get());
    CHECK(hook.Layout().layout == us.Id());
    CHECK_FALSE(hook.Layout().hasAltGr);

    // What Windows does on a switch: the message is SENT to the window procedure.
    ::SendMessageW(window.Get(), WM_INPUTLANGCHANGE, 0, static_cast<LPARAM>(de.Id()));
    PumpLikeSdl(window.Get());
    CHECK(hook.Layout().layout == us.Id());                    // the chain never saw it: which is why the hook polls

    active.reset();
    active.emplace(de.Id());
    hook.PollFrame(window.Get());
    CHECK(hook.Layout().layout == de.Id());
    CHECK(hook.Layout().hasAltGr);
    hook.Uninstall();
}

TEST_CASE("text input hook: Install chains it into the process message hooks", "[text-input]")
{
    TextInputHook hook;
    hook.Install();
    CHECK(hook.Installed());
    hook.SetCommandMode(true);
    MSG m{};
    m.message = WM_DEADCHAR;
    m.wParam = L'`';
    CHECK_FALSE(Arcane::RunWindowsMessageHooks(&m));
    const std::vector<TextInputEvent> ev = hook.TakeCommandModeEvents();
    REQUIRE(ev.size() == 1u);
    CHECK(ev[0].ch == U'`');
    hook.Uninstall();
    CHECK_FALSE(hook.Installed());
    CHECK(Arcane::RunWindowsMessageHooks(&m));
}
#endif   // _WIN32
