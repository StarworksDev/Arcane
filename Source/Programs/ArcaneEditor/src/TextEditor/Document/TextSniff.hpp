#pragma once

// The path and content rules every text route shares (text editor spec s1,
// s3.5, s5.3): C++ never opens in the text editor (it stays in the IDE), a
// known binary format is refused, a file with NUL bytes in its first 8 KB
// sniffs as binary (a UTF-16 BOM excepted), and the explicit text extensions
// register the text document directly.

#include <Arcane/Core/Constant.hpp>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <span>
#include <string_view>

namespace Arcane::Editor
{
    ARC_CONSTANT("spec s3.5: binary detection looks for NUL bytes in the first 8 KB")
    inline constexpr std::size_t kSniffBytes = 8192;

    enum class TextSniffResult : std::uint8_t { Text, Binary };
    [[nodiscard]] TextSniffResult SniffText(std::string_view head);

    [[nodiscard]] bool IsCppSourcePath(const std::filesystem::path& p);         // .cpp .cxx .cc .c .hpp .hxx .hh .h .inl
    [[nodiscard]] bool IsKnownBinaryExtension(const std::filesystem::path& p);
    [[nodiscard]] std::span<const std::string_view> ExplicitTextExtensions();   // lowercase, with the dot

    // A real file's verdict: not a known binary extension AND its first
    // kSniffBytes sniff as text. False when the file cannot be read (TE7-9's
    // opener asks this before routing an unknown extension to the text editor).
    [[nodiscard]] bool SniffsAsText(const std::filesystem::path& p);
}
