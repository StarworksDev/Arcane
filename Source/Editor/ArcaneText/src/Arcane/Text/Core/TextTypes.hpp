#pragma once

// The text editor's position vocabulary (spec s3.2): byte offsets, half-open
// byte ranges, rows with BYTE columns, and the anchor bias. Display columns
// (tab width, wide glyphs) belong to the view, never to these types.

#include <compare>
#include <cstdint>

namespace Arcane::Text
{
    using ByteOffset = std::uint64_t;

    struct ByteRange
    {
        ByteOffset begin = 0, end = 0;   // half-open

        [[nodiscard]] constexpr ByteOffset Size() const noexcept { return end - begin; }
        [[nodiscard]] constexpr bool Empty() const noexcept { return begin == end; }
        friend constexpr bool operator==(const ByteRange&, const ByteRange&) = default;
    };

    struct Point
    {
        std::uint32_t row = 0;
        std::uint32_t col = 0;   // BYTES from the row's first byte

        friend constexpr auto operator<=>(const Point&, const Point&) = default;
    };

    // Which side of an insertion at its own offset an anchor keeps (spec s3.2):
    // Left stays before the inserted text, Right moves after it.
    enum class Bias : std::uint8_t { Left, Right };
}
