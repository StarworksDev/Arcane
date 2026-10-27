#pragma once

// UTF-8 units (spec s3.5, s5.1). A unit is a valid scalar value (1..4 bytes)
// or ONE invalid byte. Overlongs, surrogates (ED A0..BF), values above
// U+10FFFF, stray continuation bytes and truncated sequences are invalid, and
// each of their bytes is its own unit, so an invalid file keeps its raw bytes
// and every cursor steps over them one at a time.

#include <Arcane/Modules/ArcaneTextApi.hpp>

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace Arcane::Text::Utf8
{
    struct Unit
    {
        char32_t     cp = 0;        // the scalar value, or the invalid byte's value
        std::uint8_t length = 1;    // bytes; always 1 when !valid
        bool         valid = false;
    };

    [[nodiscard]] constexpr bool IsContinuation(unsigned char b) noexcept { return (b & 0xC0u) == 0x80u; }

    // i < s.size().
    [[nodiscard]] ARC_TEXT_API Unit DecodeAt(std::string_view s, std::size_t i) noexcept;

    // The start of the unit that ends at i (0 < i <= s.size(), i a unit boundary
    // of the forward segmentation).
    [[nodiscard]] ARC_TEXT_API std::size_t PrevUnitStart(std::string_view s, std::size_t i) noexcept;

    [[nodiscard]] ARC_TEXT_API bool IsValid(std::string_view s) noexcept;
    [[nodiscard]] ARC_TEXT_API std::size_t FirstInvalid(std::string_view s) noexcept;   // std::string_view::npos when valid

    // True when s (1..3 bytes) is a proper prefix of a valid sequence that more
    // bytes could complete. The file encoder carries such a tail into the next chunk.
    [[nodiscard]] ARC_TEXT_API bool IsIncompletePrefix(std::string_view s) noexcept;

    // Appends cp as UTF-8. A surrogate (D800..DFFF) is written as its 3-byte
    // WTF-8 form, which FileCodec uses to round-trip lone UTF-16 surrogates.
    ARC_TEXT_API void Append(std::string& out, char32_t cp);

    [[nodiscard]] ARC_TEXT_API std::size_t CountUnits(std::string_view s) noexcept;
}
