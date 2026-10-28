#pragma once

// The text editor's keyboard stream (spec s5.5, D-R1). This file turns one
// frame of keyboard input into ONE ordered stream of NAMED KEYS (the navigation
// and editing keys a text widget handles itself), CHORDS (Ctrl and/or Alt with a
// letter, digit, punctuation key or Space -- TextNamedKey::Chord, rev-2 A12) and
// CHARACTERS (what the OS layout produced), in arrival order, each stamped with a
// seq from one process-wide counter. The consumer (the view, vim) reads `events`
// front to back; nothing is grouped by kind. EditorActions still fires its action
// rows from ImGui's key state; the plain view ignores Chord events, vim (TE5a-22)
// consumes them at their place.
// The character filter drops 0x00-0x1F except Tab and Enter (and DEL), so a
// Ctrl+letter's control character never doubles its chord.

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace Arcane::Editor
{
    enum class TextNamedKey : std::uint8_t
    {
        Left, Right, Up, Down, Home, End, PageUp, PageDown, Backspace, Delete, Enter, Tab, Escape,
        Insert,   // ImGuiKey_Insert / VK_INSERT: TE2's view ignores it; TE5's vim layer maps it to <Insert>
        Chord,    // rev-2 A12: Ctrl and/or Alt + a non-named key; TextKeyPress::chordChar names the key
    };

    struct TextKeyPress
    {
        TextNamedKey key = TextNamedKey::Left;
        bool ctrl = false, shift = false, alt = false;
        // Rev-2 A12: non-zero = a CHORD event (key == Chord): the key it names, a-z 0-9
        // ' , - . / ; = [ \ ] ` or space, from the key, never the layout's character.
        char32_t chordChar = 0;
    };

    enum class TextInputEventKind : std::uint8_t { Key, Char };

    struct TextInputEvent
    {
        std::uint64_t      seq = 0;                       // NextTextInputSeq(): arrival order across both sources
        TextInputEventKind kind = TextInputEventKind::Char;
        TextKeyPress       key;                           // kind == Key
        char32_t           ch = 0;                        // kind == Char
        bool               fromCommandHook = false;       // recorded by TextInputHook in command mode
    };

    // The ONE counter both the ImGui reader and TextInputHook stamp events with.
    [[nodiscard]] std::uint64_t NextTextInputSeq();

    struct RawTextInput
    {
        std::vector<TextInputEvent> events;   // this frame's keys and characters, in arrival order
        bool rightAltDown = false;            // Right Alt was held at some point this frame
        bool layoutHasAltGr = false;
    };

    struct TextInputFrame
    {
        std::vector<TextInputEvent> events;   // filtered, merged by seq; consume front to back
        bool altGrHeld = false;               // this frame's Ctrl+Alt key events are text, never chords
        bool droppedUnsupported = false;      // a U+FFFD from ImGui's 16-bit queue was dropped
    };

    // The key a chord names (rev-2 A12): a-z, 0-9, the US punctuation keys and
    // Space, lowercase; nullopt for any other key (F-keys, named keys, modifiers).
    [[nodiscard]] std::optional<char32_t> ChordKeyChar(int imguiKey);
    [[nodiscard]] std::optional<char32_t> ChordKeyCharForVirtualKey(std::uintptr_t virtualKey);

    // Merges by seq (stable) and filters per event: AltGr drops Ctrl/Alt key
    // events, chords included; characters drop 0x00-0x1F except Tab/Enter, DEL and U+FFFD; a
    // Tab/Enter character drops when its named key is in the frame; CR -> LF.
    [[nodiscard]] TextInputFrame BuildTextInputFrame(const RawTextInput& raw);

    // Every ImGui keyboard event since the last read, in ImGui's queue order: the
    // frame's InputEventsTrail, then the still-queued (trickled) tail -- each read
    // exactly once (an EventId cursor per ImGui context) -- plus ImGui's typematic
    // repeats of held named keys. DRAINS io.InputQueueCharacters (the widget that
    // owns the keyboard consumes it, as InputText does). When `hookOwnsStream`
    // (TextInputHook::OwnsStream(): command mode on a Win32 hook that is
    // installed) -- or when `commandModeEvents` is not empty -- the hook's
    // events ARE the stream: ImGui's events AND its typematic repeats are read
    // past and dropped, on EVERY such frame, also one where the hook recorded
    // nothing (a held key during the OS repeat delay). Needs a frame.
    [[nodiscard]] RawTextInput ReadImGuiTextInput(bool layoutHasAltGr, std::vector<TextInputEvent> commandModeEvents,
                                                  bool hookOwnsStream);
}
