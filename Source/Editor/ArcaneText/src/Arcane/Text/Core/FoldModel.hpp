#pragma once

// Folds (spec s4.6). Indentation-based by default -- a row is foldable if the
// next non-blank row is indented more, and the closing-bracket row stays
// visible -- plus manual folds (vim zf, a gutter action) and, from TE3, the
// grammar's foldMarkers. Folded regions are anchors (spec s3.2): Left anchors
// at the ends of the header row and the last hidden row, resolved back to rows
// on demand. Per view: each TextEditorView owns one (spec s5.1, split view).

#include <Arcane/Text/Core/Anchor.hpp>
#include <Arcane/Text/Core/Rope.hpp>
#include <Arcane/Modules/ArcaneTextApi.hpp>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

namespace Arcane::Text
{
    struct FoldRange
    {
        std::uint32_t headerRow = 0;   // stays visible
        std::uint32_t lastRow = 0;     // headerRow+1 .. lastRow are hidden

        friend constexpr bool operator==(const FoldRange&, const FoldRange&) = default;
    };

    enum class FoldSource : std::uint8_t { Indent, Marker, Manual };

    class ARC_TEXT_API FoldModel
    {
    public:
        [[nodiscard]] static std::uint32_t IndentColumns(std::string_view line, std::uint32_t tabSize) noexcept;
        [[nodiscard]] static bool IsBlank(std::string_view line) noexcept;
        [[nodiscard]] static std::optional<FoldRange> IndentRegionAt(const Rope& text, std::uint32_t row, std::uint32_t tabSize);
        [[nodiscard]] static std::vector<FoldRange> IndentRegions(const Rope& text, std::uint32_t tabSize);   // sorted by header

        bool Fold(const Rope& text, FoldRange range, FoldSource source);   // false when nothing would hide; replaces a fold with the same header
        bool Unfold(const Rope& text, std::uint32_t row);                  // every fold whose header is row or that hides row
        bool UnfoldInnermost(const Rope& text, std::uint32_t row);         // only the innermost such fold (largest header; vim zo/zd)
        void UnfoldAll() noexcept { m_folds.clear(); }
        [[nodiscard]] bool IsFoldedAt(const Rope& text, std::uint32_t headerRow) const;
        [[nodiscard]] std::vector<FoldRange> Folded(const Rope& text) const;   // valid folds, sorted by header, one per header
        void OnEdits(std::span<const EditShift> edits);
        void Prune(const Rope& text);
        [[nodiscard]] std::size_t Count() const noexcept { return m_folds.size(); }

    private:
        struct Entry
        {
            Anchor header;
            Anchor last;
            FoldSource source = FoldSource::Manual;
        };

        [[nodiscard]] static std::optional<FoldRange> Resolve(const Rope& text, const Entry& e);

        std::vector<Entry> m_folds;
    };
}
