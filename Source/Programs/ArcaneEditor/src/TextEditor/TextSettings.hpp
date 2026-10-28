#pragma once

// editor.text.* -- the text editor's reflected settings (text-editor spec s8;
// settings rule 2026-10-07). A plain struct: the reflection and ARC_SETTINGS
// live in TextSettings.cpp. The ArcaneText core never reads the registry; the
// mappers below turn the published block into the plain option structs the
// core takes, so Core tests build options directly and TextSettingsTest proves
// each mapping once.
//
// Why here (exe side) and not in the ArcaneText module:
//   - no static registrar lives in the module (text-editor plan ruling R3-1);
//   - Editor-audience settings are declared in ArcaneEditor (settings spec s3.2);
//   - the core stays registry-free.

#include <Arcane/Text/Core/FileCodec.hpp>
#include <Arcane/Text/Core/TextBuffer.hpp>
#include <Arcane/Text/Core/TextCommands.hpp>

#include <Arcane/Reflection.hpp>

#include <cstdint>

namespace Arcane::Editor
{
    // The line ending a file with no line break takes (spec s3.5, s8). A
    // settings-local enum: the core's Text::Eol carries no reflection.
    enum class TextLineEnding : std::uint8_t { LF = 0, CRLF = 1 };

    ARC_REFLECT_ENUM(TextLineEnding)
        ARC_REFLECT_ENUM_VALUE(TextLineEnding, LF)
        ARC_REFLECT_ENUM_VALUE(TextLineEnding, CRLF)
    ARC_END_REFLECT_ENUM()

    struct TextSettings
    {
        std::uint32_t undoGroupMs = 300;   // typing within this window joins the previous undo step
        std::uint32_t undoMemoryMB = 64;   // undo history kept per document; oldest steps drop first
        TextLineEnding defaultLineEnding = TextLineEnding::LF;   // per project: a project may standardise on CRLF
        std::uint32_t tabSize = 4;    // per project: a tab's width and the indent unit's (spec s6.4: editor-wide, vim too)
        bool insertSpaces = true;     // per project: indent with spaces (true) or tab characters
        bool autoIndent = true;       // Enter keeps the current row's indentation
        std::uint32_t maxCursors = 10000;   // more cursors than this asks first (spec s3.2)
    };

    [[nodiscard]] inline Text::UndoPolicy ToUndoPolicy(const TextSettings& s) noexcept
    {
        Text::UndoPolicy p;
        p.groupMs = s.undoGroupMs;
        p.memoryBytes = std::uint64_t(s.undoMemoryMB) * 1024u * 1024u;
        return p;
    }

    [[nodiscard]] inline Text::Eol ToEol(TextLineEnding e) noexcept { return e == TextLineEnding::CRLF ? Text::Eol::CRLF : Text::Eol::LF; }

    [[nodiscard]] inline Text::DecodeOptions ToDecodeOptions(const TextSettings& s) noexcept
    {
        Text::DecodeOptions o;
        o.defaultEol = ToEol(s.defaultLineEnding);
        return o;
    }

    // The editing options the core reads from the settings. Grammar-derived
    // fields (word characters, comment tokens) and view-owned pointers (display
    // map, column model) are left as the caller set them.
    inline void ApplyEditSettings(const TextSettings& s, Text::EditContext& ctx) noexcept
    {
        ctx.tabSize = s.tabSize;
        ctx.insertSpaces = s.insertSpaces;
        ctx.autoIndent = s.autoIndent;
        ctx.maxCursors = s.maxCursors;
    }
}
