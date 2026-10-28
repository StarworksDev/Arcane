#include "TextEditor/View/TextInput.hpp"

#include <Arcane/Text/Core/Utf8.hpp>   // Text::Utf8::Append: the one UTF-8 encoder (CANON B13)

#include <imgui.h>
#include <imgui_internal.h>   // ImGuiContext::InputEventsTrail / InputEventsQueue, ImGuiInputEvent, GetKeyData, AddContextHook

#include <algorithm>
#include <atomic>
#include <optional>

namespace Arcane::Editor
{
    namespace
    {
        bool HasKey(const std::vector<TextInputEvent>& events, TextNamedKey k)
        {
            return std::any_of(events.begin(), events.end(),
                               [&](const TextInputEvent& e) { return e.kind == TextInputEventKind::Key && e.key.key == k; });
        }

        struct KeyMap
        {
            ImGuiKey     imgui;
            TextNamedKey named;
        };
        constexpr KeyMap kKeyMap[] = {
            { ImGuiKey_LeftArrow, TextNamedKey::Left },    { ImGuiKey_RightArrow, TextNamedKey::Right },
            { ImGuiKey_UpArrow, TextNamedKey::Up },        { ImGuiKey_DownArrow, TextNamedKey::Down },
            { ImGuiKey_Home, TextNamedKey::Home },         { ImGuiKey_End, TextNamedKey::End },
            { ImGuiKey_PageUp, TextNamedKey::PageUp },     { ImGuiKey_PageDown, TextNamedKey::PageDown },
            { ImGuiKey_Backspace, TextNamedKey::Backspace }, { ImGuiKey_Delete, TextNamedKey::Delete },
            { ImGuiKey_Enter, TextNamedKey::Enter },       { ImGuiKey_KeypadEnter, TextNamedKey::Enter },
            { ImGuiKey_Tab, TextNamedKey::Tab },           { ImGuiKey_Escape, TextNamedKey::Escape },
            { ImGuiKey_Insert, TextNamedKey::Insert },
        };

        std::optional<TextNamedKey> Named(ImGuiKey key)
        {
            for (const KeyMap& m : kKeyMap)
                if (m.imgui == key)
                    return m.named;
            return std::nullopt;
        }

        // Rev-2 A12: the punctuation keys a chord may name (the letters and digits
        // are the contiguous ImGuiKey_A..Z / ImGuiKey_0..9 ranges).
        struct ChordPunct
        {
            ImGuiKey imgui;
            char32_t ch;
        };
        constexpr ChordPunct kChordPunct[] = {
            { ImGuiKey_Apostrophe, U'\'' }, { ImGuiKey_Comma, U',' },        { ImGuiKey_Minus, U'-' },
            { ImGuiKey_Period, U'.' },      { ImGuiKey_Slash, U'/' },        { ImGuiKey_Semicolon, U';' },
            { ImGuiKey_Equal, U'=' },       { ImGuiKey_LeftBracket, U'[' },  { ImGuiKey_Backslash, U'\\' },
            { ImGuiKey_RightBracket, U']' }, { ImGuiKey_GraveAccent, U'`' }, { ImGuiKey_Space, U' ' },
        };

        // Every key a chord may name, for the typematic sweep.
        template <class F>
        void ForEachChordKey(F&& f)
        {
            for (int k = ImGuiKey_0; k <= ImGuiKey_9; ++k) f(static_cast<ImGuiKey>(k));
            for (int k = ImGuiKey_A; k <= ImGuiKey_Z; ++k) f(static_cast<ImGuiKey>(k));
            for (const ChordPunct& p : kChordPunct) f(p.imgui);
        }

        TextInputEvent ChordEvent(char32_t key, bool ctrl, bool shift, bool alt)
        {
            TextInputEvent ev;
            ev.seq = NextTextInputSeq();
            ev.kind = TextInputEventKind::Key;
            ev.key = TextKeyPress{ TextNamedKey::Chord, ctrl, shift, alt, key };
            return ev;
        }

        // Which ImGui events the stream has read, per ImGui context. EventId is
        // unique and increasing within a context; a destroyed context forgets its
        // cursor (a new context at the same address starts from zero).
        struct ImGuiReadCursor
        {
            ImGuiContext* context = nullptr;
            ImU32         lastEventId = 0;
            bool          ctrl = false, shift = false, alt = false, rightAlt = false;   // as of lastEventId
        };

        std::vector<ImGuiReadCursor>& Cursors()
        {
            static std::vector<ImGuiReadCursor> cursors;
            return cursors;
        }

        void ForgetContext(ImGuiContext* ctx, ImGuiContextHook*)
        {
            std::erase_if(Cursors(), [ctx](const ImGuiReadCursor& c) { return c.context == ctx; });
        }

        ImGuiReadCursor& CursorFor(ImGuiContext& g)
        {
            for (ImGuiReadCursor& c : Cursors())
                if (c.context == &g)
                    return c;
            ImGuiContextHook hook;
            hook.Type = ImGuiContextHookType_Shutdown;
            hook.Callback = &ForgetContext;
            ImGui::AddContextHook(&g, &hook);
            ImGuiReadCursor fresh;
            fresh.context = &g;
            Cursors().push_back(fresh);
            return Cursors().back();
        }

        // The modifier state just BEFORE `first` (the oldest unread event): an
        // event for a modifier flips it (ImGui drops duplicate downs/ups), so the
        // state before its first unread event is the opposite; with none unread,
        // the processed key state is current.
        bool StateBefore(ImGuiContext& g, const std::vector<const ImGuiInputEvent*>& unread, ImGuiKey mod)
        {
            for (const ImGuiInputEvent* e : unread)
                if (e->Type == ImGuiInputEventType_Key && e->Key.Key == mod)
                    return !e->Key.Down;
            return ImGui::GetKeyData(&g, mod)->Down;
        }
    }

    std::uint64_t NextTextInputSeq()
    {
        static std::atomic<std::uint64_t> counter{ 0 };
        return ++counter;
    }

    std::optional<char32_t> ChordKeyChar(int imguiKey)
    {
        if (imguiKey >= ImGuiKey_A && imguiKey <= ImGuiKey_Z)
            return static_cast<char32_t>(U'a' + (imguiKey - ImGuiKey_A));
        if (imguiKey >= ImGuiKey_0 && imguiKey <= ImGuiKey_9)
            return static_cast<char32_t>(U'0' + (imguiKey - ImGuiKey_0));
        for (const ChordPunct& p : kChordPunct)
            if (p.imgui == imguiKey)
                return p.ch;
        return std::nullopt;
    }

    std::optional<char32_t> ChordKeyCharForVirtualKey(std::uintptr_t vk)
    {
        if (vk >= 'A' && vk <= 'Z')
            return static_cast<char32_t>(U'a' + (vk - 'A'));
        if (vk >= '0' && vk <= '9')
            return static_cast<char32_t>(U'0' + (vk - '0'));
        switch (vk)   // the VK_OEM_* codes (winuser.h values; this file stays free of windows.h)
        {
        case 0xDE: return U'\'';   // VK_OEM_7
        case 0xBC: return U',';    // VK_OEM_COMMA
        case 0xBD: return U'-';    // VK_OEM_MINUS
        case 0xBE: return U'.';    // VK_OEM_PERIOD
        case 0xBF: return U'/';    // VK_OEM_2
        case 0xBA: return U';';    // VK_OEM_1
        case 0xBB: return U'=';    // VK_OEM_PLUS
        case 0xDB: return U'[';    // VK_OEM_4
        case 0xDC: return U'\\';   // VK_OEM_5
        case 0xDD: return U']';    // VK_OEM_6
        case 0xC0: return U'`';    // VK_OEM_3
        case 0x20: return U' ';    // VK_SPACE
        default:   return std::nullopt;
        }
    }

    TextInputFrame BuildTextInputFrame(const RawTextInput& raw)
    {
        TextInputFrame f;
        f.altGrHeld = raw.layoutHasAltGr && raw.rightAltDown;
        std::vector<TextInputEvent> ordered = raw.events;
        std::stable_sort(ordered.begin(), ordered.end(),
                         [](const TextInputEvent& a, const TextInputEvent& b) { return a.seq < b.seq; });   // merge by seq
        std::vector<TextInputEvent> keys;
        for (const TextInputEvent& e : ordered)
            if (e.kind == TextInputEventKind::Key && !(f.altGrHeld && (e.key.ctrl || e.key.alt)))
                keys.push_back(e);
        const bool tabKey = HasKey(keys, TextNamedKey::Tab);
        const bool enterKey = HasKey(keys, TextNamedKey::Enter);
        for (const TextInputEvent& e : ordered)
        {
            if (e.kind == TextInputEventKind::Key)
            {
                if (f.altGrHeld && (e.key.ctrl || e.key.alt))
                    continue;   // AltGr (Left Ctrl + Right Alt) is text: never a chord
                f.events.push_back(e);
                continue;
            }
            char32_t c = e.ch;
            if (c == 0xFFFD) { f.droppedUnsupported = true; continue; }
            if (c == U'\t') { if (tabKey) continue; }
            else if (c == U'\r' || c == U'\n') { if (enterKey) continue; c = U'\n'; }
            else if (c < 0x20 || c == 0x7F) continue;
            TextInputEvent out = e;
            out.ch = c;
            f.events.push_back(out);
        }
        return f;
    }

    RawTextInput ReadImGuiTextInput(bool layoutHasAltGr, std::vector<TextInputEvent> commandModeEvents, bool hookOwnsStream)
    {
        RawTextInput raw;
        raw.layoutHasAltGr = layoutHasAltGr;
        ImGuiContext& g = *ImGui::GetCurrentContext();
        ImGuiIO& io = g.IO;
        ImGuiReadCursor& cursor = CursorFor(g);

        // The unread events, in queue order: what this NewFrame processed (the
        // trail), then what ImGui's trickling left queued for a later frame.
        std::vector<const ImGuiInputEvent*> unread;
        for (const ImGuiInputEvent& e : g.InputEventsTrail)
            if (e.EventId > cursor.lastEventId)
                unread.push_back(&e);
        for (const ImGuiInputEvent& e : g.InputEventsQueue)
            if (e.EventId > cursor.lastEventId)
                unread.push_back(&e);

        // A gap (the view did not read for a while, or a fresh cursor): the
        // carried modifiers are stale, so derive them again.
        if (!unread.empty() && unread.front()->EventId != cursor.lastEventId + 1)
        {
            cursor.ctrl = StateBefore(g, unread, ImGuiMod_Ctrl);
            cursor.shift = StateBefore(g, unread, ImGuiMod_Shift);
            cursor.alt = StateBefore(g, unread, ImGuiMod_Alt);
            cursor.rightAlt = StateBefore(g, unread, ImGuiKey_RightAlt);
        }

        // Fix round 1: ownership is the hook's MODE, not whether it recorded
        // anything this frame. While a key is held (the OS repeat delay, and
        // most repeat frames) the hook may record nothing, and ImGui's own
        // typematic repeats must not leak into vim's stream then.
        const bool commandFrame = hookOwnsStream || !commandModeEvents.empty();
        bool rightAltSeen = cursor.rightAlt;
        for (const ImGuiInputEvent* e : unread)
        {
            cursor.lastEventId = e->EventId;
            if (e->Type == ImGuiInputEventType_Key)
            {
                const ImGuiKey k = e->Key.Key;
                if (k == ImGuiMod_Ctrl)       { cursor.ctrl = e->Key.Down; continue; }
                if (k == ImGuiMod_Shift)      { cursor.shift = e->Key.Down; continue; }
                if (k == ImGuiMod_Alt)        { cursor.alt = e->Key.Down; continue; }
                if (k == ImGuiKey_RightAlt)   { cursor.rightAlt = e->Key.Down; rightAltSeen = rightAltSeen || e->Key.Down; continue; }
                if (!e->Key.Down || commandFrame)
                    continue;
                if (const std::optional<TextNamedKey> named = Named(k))
                {
                    TextInputEvent ev;
                    ev.seq = NextTextInputSeq();
                    ev.kind = TextInputEventKind::Key;
                    ev.key = TextKeyPress{ *named, cursor.ctrl, cursor.shift, cursor.alt };
                    raw.events.push_back(ev);
                }
                else if (cursor.ctrl || cursor.alt)   // rev-2 A12: a chord, at its place in the queue
                    if (const std::optional<char32_t> key = ChordKeyChar(k))
                        raw.events.push_back(ChordEvent(*key, cursor.ctrl, cursor.shift, cursor.alt));
            }
            else if (e->Type == ImGuiInputEventType_Text && !commandFrame)
            {
                TextInputEvent ev;
                ev.seq = NextTextInputSeq();
                ev.kind = TextInputEventKind::Char;
                ev.ch = static_cast<char32_t>(e->Text.Char);
                raw.events.push_back(ev);
            }
        }

        if (commandFrame)
            raw.events = std::move(commandModeEvents);   // the hook owns the stream; ImGui's copies and repeats are dropped
        else
            // Typematic repeats: ImGui filters repeated OS downs as duplicates, so a
            // held key repeats only through ImGui's own KeyRepeatDelay/Rate. The press
            // itself (DownDuration == 0) came from the queue above.
        {
            for (const KeyMap& m : kKeyMap)
                if (ImGui::GetKeyData(&g, m.imgui)->DownDuration > 0.0f && ImGui::IsKeyPressed(m.imgui, true))
                {
                    TextInputEvent ev;
                    ev.seq = NextTextInputSeq();
                    ev.kind = TextInputEventKind::Key;
                    ev.key = TextKeyPress{ m.named, io.KeyCtrl, io.KeyShift, io.KeyAlt };
                    raw.events.push_back(ev);
                }
            if (io.KeyCtrl || io.KeyAlt)   // a held chord repeats too (vim's Ctrl-D, Ctrl-E ...)
                ForEachChordKey([&](ImGuiKey key)
                {
                    if (ImGui::GetKeyData(&g, key)->DownDuration > 0.0f && ImGui::IsKeyPressed(key, true))
                        raw.events.push_back(ChordEvent(*ChordKeyChar(key), io.KeyCtrl, io.KeyShift, io.KeyAlt));
                });
        }

        io.InputQueueCharacters.resize(0);
        raw.rightAltDown = rightAltSeen || ImGui::IsKeyDown(ImGuiKey_RightAlt);
        return raw;
    }
}
