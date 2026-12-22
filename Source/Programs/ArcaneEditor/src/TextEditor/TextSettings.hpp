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
#include <Arcane/Text/Core/TextSearch.hpp>
#include <Arcane/Text/Syntax/SyntaxLimits.hpp>

#include <Arcane/Reflection.hpp>

#include <cstdint>
#include <string>

namespace Arcane::Editor
{
    // The line ending a file with no line break takes (spec s3.5, s8). A
    // settings-local enum: the core's Text::Eol carries no reflection.
    enum class TextLineEnding : std::uint8_t { LF = 0, CRLF = 1 };

    ARC_REFLECT_ENUM(TextLineEnding)
        ARC_REFLECT_ENUM_VALUE(TextLineEnding, LF)
        ARC_REFLECT_ENUM_VALUE(TextLineEnding, CRLF)
    ARC_END_REFLECT_ENUM()

    // editor.text.lineNumbers (spec s5.1). Stored by ordinal: append only.
    enum class TextLineNumbers : std::uint8_t
    {
        Off      = 0,
        Absolute = 1,
        Relative = 2,
        Hybrid   = 3,   // relative distances, the current row absolute
    };

    ARC_REFLECT_ENUM(TextLineNumbers)
        ARC_REFLECT_ENUM_VALUE(TextLineNumbers, Off)
        ARC_REFLECT_ENUM_VALUE(TextLineNumbers, Absolute)
        ARC_REFLECT_ENUM_VALUE(TextLineNumbers, Relative)
        ARC_REFLECT_ENUM_VALUE(TextLineNumbers, Hybrid)
    ARC_END_REFLECT_ENUM()

    // editor.text.renderWhitespace (TE4-3, spec s5.1). Ordinals are the cvar's
    // values: append only. Mirrors Text::WhitespaceMode (TE4-9) by ordinal.
    enum class RenderWhitespace : std::uint8_t { None = 0, Boundary = 1, Selection = 2, All = 3 };

    ARC_REFLECT_ENUM(RenderWhitespace)
        ARC_REFLECT_ENUM_VALUE(RenderWhitespace, None)
        ARC_REFLECT_ENUM_VALUE(RenderWhitespace, Boundary)
        ARC_REFLECT_ENUM_VALUE(RenderWhitespace, Selection)
        ARC_REFLECT_ENUM_VALUE(RenderWhitespace, All)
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
        // ---- TE2: the first visible editor (spec s3.5, s5.1, s5.3) ----
        std::string     font                   = "JetBrains Mono";   // a family from the Fonts page list (Restart)
        float           fontSize               = 16.0f;              // px at zoom 1; Ctrl+wheel zooms per document
        TextLineNumbers lineNumbers            = TextLineNumbers::Absolute;
        bool            caretBlink             = true;
        bool            highlightCurrentLine   = true;
        std::uint32_t   openMaxMB              = 512;                // above it: "open externally" (Dev)
        std::uint32_t   recentWriteSeconds     = 10;                 // a save after an external write this recent asks first (Dev)
        bool            ensureFinalNewline     = false;
        bool            trimTrailingWhitespace = false;
        double          watchPollSeconds       = 1.0;                // external-change poll; appends land at once, rewrites once settled (TE2-17, D-R10) (Dev)
        // TE3 (spec s3.5, s4.1-s4.4, s4.6): syntax. The time budgets, regex
        // limits and bracket scan defaults are provisional until TE3-32
        // measures them.
        std::uint32_t syntaxMaxMB            = 32;
        std::uint32_t longLineMaxBytes       = 65536;
        std::uint32_t tokenizeLineBudgetUs   = 2000;
        std::uint32_t highlightFrameBudgetMs = 4;
        std::uint32_t syncCatchUpLines       = 200;
        std::uint32_t syncCatchUpBudgetUs    = 2000;
        std::uint32_t regexMatchLimit        = 1000000;
        std::uint32_t regexDepthLimit        = 10000;
        std::uint32_t bracketScanMaxLines    = 10000;
        std::string   languageByExtension;   // ".cfg=INI;.txt=Markdown" (Text::ParseLanguageOverrides)
        // TE4-8 fix round 2: SearchWorker's line-path Count slice (Text::SearchLimits::countSliceBytes;
        // SearchLimitsFromSettings, TE4-11, maps it). PROVISIONAL 1 MiB: reasoned, not measured -- the
        // Release 400 MB / 16 ms measurement is TE6-19/20.
        std::uint32_t searchCountSliceBytes  = static_cast<std::uint32_t>(Text::kDefaultCountSliceBytes);   // 1 MiB
        // ---- TE4 (spec s5.1, s4.2, s8) ----
        std::string      rulers               = "";                         // "80, 120": a vertical ruler per column
        RenderWhitespace renderWhitespace     = RenderWhitespace::Selection;
        bool             indentGuides         = true;
        std::uint32_t    multilineSearchMaxMB = 64;                         // spec s4.2 (u32: CANON A12)
        bool             detectIndentation    = true;                       // a file's own indentation wins (TE4-18)
        bool             autoClosePairs       = true;                       // the grammar's autoClose pairs (TE4-22)
    };

    // editor.text.* -> the syntax engine's plain limits (MB -> bytes, ms -> us).
    [[nodiscard]] Arcane::Text::SyntaxLimits ToSyntaxLimits(const TextSettings& s);

    // editor.text.follow.* (D-R10). A field's cvar is <category>.<field>, so the
    // dotted name lives in its own one-field block (category editor.text.follow).
    struct TextFollowSettings
    {
        // A replacement (rewrite, truncation, rotation) that is still changing this
        // long after it was first seen loads as it is. Measured: TE2-17 Step 3b.
        std::uint32_t maxDebounceMs = 2000;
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
