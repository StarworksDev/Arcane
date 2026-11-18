#pragma once

// Search edits (text editor spec s2.1, s3.2, s5.2; TE4-7): replacement
// expansion, Replace / Replace All as ONE undo step, matches -> selections and
// the cursor gate. Every edit runs through TextCommands::EditAndMap (the single
// mutation layer); TE1-17 owns Ctrl+D / Alt+F3.

#include <Arcane/Modules/ArcaneTextApi.hpp>
#include <Arcane/Text/Core/Selection.hpp>
#include <Arcane/Text/Core/TextBuffer.hpp>
#include <Arcane/Text/Core/TextCommands.hpp>
#include <Arcane/Text/Core/TextSearch.hpp>

#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace Arcane::Text
{
    // One match's replacement. Plain mode: the text as typed. Regex mode: $0-$99 and ${n}
    // are capture groups ($$ is '$'); \n \t \\ are a line break, a tab, a backslash. An
    // unset or missing group expands to "". "$10" is group 10 when the pattern HAS ten
    // groups (hit.captureCount), else group 1 followed by '0'.
    [[nodiscard]] ARC_TEXT_API std::string ExpandReplacement(std::string_view replacement, const SearchHit& hit, bool regex);

    // Replace cmd's selections with ranges (begin = anchor, end = head); ranges[primary] is the
    // primary (spec s3.4). An undo-group boundary first, as TE1's motions, then
    // TextCommands::SetSelections -- the one way TE4 moves selections (spec s2.1).
    ARC_TEXT_API void AssignSelections(TextCommands& cmd, std::span<const ByteRange> ranges, std::size_t primary);

    enum class CursorGate : std::uint8_t { Empty, Proceed, NeedsConfirmation };
    // Spec s3.2: making cursors from matches asks first above editor.text.maxCursors.
    [[nodiscard]] ARC_TEXT_API CursorGate CheckCursorCount(std::uint64_t count, std::uint32_t maxCursors) noexcept;

    namespace SearchCommands
    {
        // Spec s5.2: every op in ONE transaction (TransactionKind::Other), so one Ctrl+Z. `ops` are in
        // match order; an empty op followed by one at the same begin (pcre2demo's "" then "a") merge.
        ARC_TEXT_API void ReplaceAll(TextBuffer& buffer, SelectionSet& sels, std::vector<EditOp> ops);
        // One match replaced as its own undo step; a selection equal to it now covers the replacement.
        ARC_TEXT_API bool ReplaceOne(TextBuffer& buffer, SelectionSet& sels, ByteRange match, std::string_view text);
        // Matches -> selections; the first range at or after `focus` (else the last) is primary.
        ARC_TEXT_API void SelectRanges(TextCommands& cmd, std::span<const ByteRange> ranges, ByteOffset focus);
    }
}
