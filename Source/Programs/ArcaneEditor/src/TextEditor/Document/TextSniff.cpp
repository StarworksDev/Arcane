#include "TextEditor/Document/TextSniff.hpp"

#include "TextEditor/Document/TextFileIO.hpp"

#include <algorithm>
#include <optional>
#include <string>

namespace Arcane::Editor
{
    namespace
    {
        std::string LowerExt(const std::filesystem::path& p)
        {
            const std::u8string u = p.extension().u8string();
            std::string ext(reinterpret_cast<const char*>(u.data()), u.size());
            std::transform(ext.begin(), ext.end(), ext.begin(),
                           [](unsigned char c) { return static_cast<char>(c >= 'A' && c <= 'Z' ? c + ('a' - 'A') : c); });
            return ext;
        }

        bool In(std::span<const std::string_view> set, std::string_view ext)
        {
            return std::find(set.begin(), set.end(), ext) != set.end();
        }

        constexpr std::string_view kCpp[] = { ".cpp", ".cxx", ".cc", ".c", ".hpp", ".hxx", ".hh", ".h", ".inl" };
        constexpr std::string_view kBinary[] = {
            ".png", ".jpg", ".jpeg", ".tga", ".bmp", ".hdr", ".dds", ".ktx", ".ktx2", ".psd", ".exr",
            ".wav", ".ogg", ".mp3", ".flac", ".ttf", ".otf", ".glb", ".fbx",
            ".exe", ".dll", ".pdb", ".lib", ".obj", ".exp", ".ilk", ".dmp", ".bin",
            ".zip", ".7z", ".rar", ".gz", ".pak", ".arcart",
        };
        constexpr std::string_view kText[] = {
            ".md", ".markdown", ".txt", ".log", ".ini", ".cfg", ".conf", ".toml", ".yaml", ".yml", ".xml",
            ".json", ".jsonc", ".csv", ".tsv", ".hlsl", ".hlsli", ".fx", ".lua", ".bat", ".cmd", ".ps1", ".psm1",
            ".sh", ".bash", ".gitignore", ".gitattributes", ".editorconfig",
            ".arcsyntax", ".arctheme", ".arcproj", ".meta",
        };
    }

    TextSniffResult SniffText(std::string_view head)
    {
        if (head.starts_with("\xFF\xFE") || head.starts_with("\xFE\xFF"))
            return TextSniffResult::Text;   // UTF-16 with a BOM: NULs are expected
        const std::string_view window = head.substr(0, std::min(head.size(), kSniffBytes));
        return window.find('\0') == std::string_view::npos ? TextSniffResult::Text : TextSniffResult::Binary;
    }

    bool IsCppSourcePath(const std::filesystem::path& p) { return In(kCpp, LowerExt(p)); }
    bool IsKnownBinaryExtension(const std::filesystem::path& p) { return In(kBinary, LowerExt(p)); }
    std::span<const std::string_view> ExplicitTextExtensions() { return kText; }

    bool SniffsAsText(const std::filesystem::path& p)
    {
        if (IsKnownBinaryExtension(p))
            return false;
        const std::optional<std::string> head = ReadRangeShared(p, 0, kSniffBytes);   // shorter when the file is
        return head && SniffText(*head) == TextSniffResult::Text;
    }
}
