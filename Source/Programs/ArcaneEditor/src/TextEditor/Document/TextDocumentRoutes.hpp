#pragma once

// How text files reach the text editor (spec s5.3): the explicit text
// extensions register TextDocument directly; any other path no extension
// factory claims falls back to it when it sniffs as text (a known binary
// format, or NUL bytes in the first 8 KB, is refused with a message);
// documents are keyed by their canonical path. A C/C++ source is not claimed
// (an interim rule: TE7-9's FileOpener owns C++ opens and removes it, D15).

#include "Documents/DocumentHost.hpp"
#include "TextEditor/Document/TextDocument.hpp"

#include <Arcane/Guid.hpp>
#include <Arcane/Host/VerifyReport.hpp>

#include <filesystem>
#include <functional>
#include <optional>
#include <string_view>

namespace Arcane::Editor
{
    struct TextRouteServices
    {
        // Passed to every TextDocument::Open. `document.afterSave` is assigned only
        // by TE6-12's ComposeTextAfterSave (D-R7), never here.
        TextDocumentServices document;
        std::function<std::optional<std::filesystem::path>(const Arcane::Guid&)> resolveGuid;     // OpenAt(guid)
    };
    // Call AFTER the dedicated editors' RegisterFactory calls: an extension
    // that already has a factory keeps it.
    void RegisterTextDocumentRoutes(DocumentHost& host, TextRouteServices services);

    // "path[:line[:col]]" with 1-based line/col (the Console / --open-path /
    // compiler spelling) -> the path and a 0-based point. A drive letter's
    // colon never starts a line number. `:col` is a 1-based CHARACTER column
    // and `point.col` keeps it as a 0-based CHARACTER column (not a byte
    // column): apply it with OpenAtPathAndPoint, which converts it on the
    // target row. TE7-11 re-routes these callers through FileOpener with
    // `Openers::PositionFrom(point.row + 1, point.col + 1)` (a character-column
    // FilePosition).
    struct PathAndPoint
    {
        std::filesystem::path path;
        Arcane::Text::Point   point;   // row and CHARACTER column, both 0-based
    };
    [[nodiscard]] PathAndPoint SplitPathAndPoint(std::string_view text);
    // (row, CHARACTER column) -> (row, BYTE column) on `text`: the row clamps to
    // the last row, the column walks that row's UTF-8 (Text::Utf8::DecodeAt) and
    // clamps to its byte length -- never inside a multi-byte character.
    [[nodiscard]] Arcane::Text::Point CharColumnToByteColumn(const Arcane::Text::Rope& text, Arcane::Text::Point at);
    // Open (or focus) `at.path` and go to `at.point`: a TextDocument converts the
    // character column on its buffer (CharColumnToByteColumn) and RevealPoints the
    // byte point; any other document gets the point as parsed. Null when nothing opens it.
    EditorDocument* OpenAtPathAndPoint(DocumentHost& host, const PathAndPoint& at);

    // The report's line-ending id: "lf" | "crlf" | "cr". (The encoding id is
    // TE1-11's Text::EncodingId -- one list, no second spelling here.)
    [[nodiscard]] const char* TextEolId(Text::Eol eol);
    // What the verify report says about one open text document (its textDocuments entry, TE2-21).
    [[nodiscard]] Arcane::VerifyReport::TextDocumentFacts TextReportFacts(TextDocument& doc);
}
