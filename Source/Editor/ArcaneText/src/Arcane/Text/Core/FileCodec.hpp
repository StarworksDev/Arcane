#pragma once

// File bytes <-> buffer text (spec s3.5). Pure: no file I/O (TE2's TextFileIO
// reads and writes; this converts). Every supported encoding, BOM and line
// ending round-trips byte-identical when unedited:
//   - UTF-8 (BOM kept if present), UTF-16 LE/BE with BOM, Windows-1252 (only
//     when forced -- Reopen with Encoding);
//   - invalid UTF-8 and binary (NUL in the first 8 KB) keep their RAW bytes and
//     are read-only; a UTF-16 lone surrogate is kept as WTF-8, read-only;
//   - line breaks become '\n'; the EolMap records each one's original style.

#include <Arcane/Text/Core/EolMap.hpp>
#include <Arcane/Text/Core/Rope.hpp>
#include <Arcane/Modules/ArcaneTextApi.hpp>

#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

namespace Arcane::Text
{
    enum class TextEncoding : std::uint8_t { Utf8, Utf8Bom, Utf16LE, Utf16BE, Windows1252 };
    enum class ReadOnlyReason : std::uint8_t { None, InvalidUtf8, InvalidUtf16, Binary };

    struct DecodeOptions
    {
        std::optional<TextEncoding> forced;   // Utf8 or Windows1252 (Reopen with Encoding); any other value = none: detection runs
        Eol defaultEol = Eol::LF;              // for a file with no line break (editor.text.defaultLineEnding)
    };

    struct DecodedText
    {
        std::string text;   // '\n' breaks only
        EolMap eols;
        TextEncoding encoding = TextEncoding::Utf8;
        ReadOnlyReason readOnly = ReadOnlyReason::None;
        // Trailing input bytes NOT decoded: 1 when a UTF-16 body has an odd
        // length (a writer mid-unit; the next append completes it), else 0. A
        // caller tracking the file syncs to bytes.size() - heldBytes.
        std::size_t heldBytes = 0;
    };

    struct EncodeError
    {
        std::uint32_t row = 0;
        std::uint32_t byteCol = 0;
        std::uint32_t value = 0;   // the code point the target lacks, or the invalid byte
        std::string message;
    };

    // True when the encoding writes a byte-order mark (UTF-16 always does).
    [[nodiscard]] constexpr bool EncodingHasBom(TextEncoding e) noexcept
    {
        return e == TextEncoding::Utf8Bom || e == TextEncoding::Utf16LE || e == TextEncoding::Utf16BE;
    }

    // The stable identity string stored by recovery markers, view state and the
    // automation report: "utf-8", "utf-8-bom", "utf-16le", "utf-16be",
    // "windows-1252". EncodingFromId is the inverse (ASCII case-insensitive);
    // an unknown id gives nullopt. The UI label is Editor::EncodingLabel (TE2-15).
    [[nodiscard]] ARC_TEXT_API std::string_view EncodingId(TextEncoding e) noexcept;
    [[nodiscard]] ARC_TEXT_API std::optional<TextEncoding> EncodingFromId(std::string_view id) noexcept;

    [[nodiscard]] ARC_TEXT_API bool LooksBinary(std::string_view bytes) noexcept;
    [[nodiscard]] ARC_TEXT_API DecodedText DecodeFile(std::string_view bytes, const DecodeOptions& options = {});

    // BOM-less bytes in a KNOWN encoding -- an appended tail (TE2-17). Nothing is
    // detected: Utf8/Utf8Bom follow the UTF-8 rules (raw bytes kept, InvalidUtf8,
    // else Binary on a NUL; a leading EF BB BF is text), Utf16LE/BE decode without
    // a BOM (a lone surrogate -> WTF-8, InvalidUtf16), Windows1252 maps every
    // byte. Line breaks fold exactly as DecodeFile's; no break -> defaultEol.
    // The caller passes complete units only (TE2-4 CompleteTailLength); an odd
    // UTF-16 byte count is a caller bug (asserted; the last byte is dropped and
    // the result is InvalidUtf16, so the document goes read-only, never wrong).
    [[nodiscard]] ARC_TEXT_API DecodedText DecodeFragment(std::string_view bytes, TextEncoding encoding, Eol defaultEol);

    [[nodiscard]] ARC_TEXT_API std::expected<std::string, EncodeError> EncodeFile(const Rope& text, const EolMap& eols, TextEncoding encoding);

    // CRLF / CR / LF -> '\n'; dominant = most frequent (ties LF > CRLF > CR),
    // none -> defaultEol; the rest are exceptions.
    [[nodiscard]] ARC_TEXT_API std::pair<std::string, EolMap> SplitLineEndings(std::string_view text, Eol defaultEol);
}
