#pragma once

// Grapheme cluster boundaries (spec s5.1): a UAX #29 SUBSET -- CR LF and
// controls (GB3-5), combining marks (Grapheme_Extend plus a SpacingMark subset,
// GB9/9a), ZWJ emoji sequences (GB11) and regional-indicator pairs (GB12/13).
// NOT covered: Hangul L/V/T jamo sequences (GB6-8), Prepend (GB9b), Indic
// conjunct breaks (GB9c). Each invalid UTF-8 byte is its own cluster with a
// break on both sides (spec s3.5), so cursors step over invalid bytes one at a time.
//
// Grapheme-correct cursor movement does not fix rendering: complex shaping,
// bidi and colour emoji are ImGui display limits (spec s1.2).

#include <Arcane/Modules/ArcaneTextApi.hpp>
#include <Arcane/Text/Core/Rope.hpp>

#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>

namespace Arcane::Text
{
    enum class GraphemeClass : std::uint8_t
    {
        Other,
        CR,
        LF,
        Control,
        Extend,
        ZWJ,
        SpacingMark,
        RegionalIndicator,
        ExtendedPictographic,
    };

    struct CodePointRange
    {
        char32_t lo, hi;   // inclusive
    };

    [[nodiscard]] ARC_TEXT_API GraphemeClass ClassifyGrapheme(char32_t cp) noexcept;

    namespace Detail
    {
        // The sorted range table behind a class (Control, Extend, SpacingMark,
        // ExtendedPictographic); empty for the others. For the tests.
        [[nodiscard]] ARC_TEXT_API std::span<const CodePointRange> GraphemeTable(GraphemeClass c) noexcept;
    }

    // In a string whose index 0 is a cluster boundary.
    [[nodiscard]] ARC_TEXT_API std::size_t NextGraphemeBoundary(std::string_view s, std::size_t i) noexcept;   // i a boundary < size
    [[nodiscard]] ARC_TEXT_API std::size_t PrevGraphemeBoundary(std::string_view s, std::size_t i) noexcept;   // 0 < i <= size
    [[nodiscard]] ARC_TEXT_API std::size_t CountGraphemes(std::string_view s) noexcept;

    // Over a rope; `at` is a cluster boundary (every cursor position is).
    [[nodiscard]] ARC_TEXT_API ByteOffset NextGraphemeBoundary(const Rope& text, ByteOffset at);   // Size() when at >= Size()
    [[nodiscard]] ARC_TEXT_API ByteOffset PrevGraphemeBoundary(const Rope& text, ByteOffset at);   // 0 when at == 0
}
