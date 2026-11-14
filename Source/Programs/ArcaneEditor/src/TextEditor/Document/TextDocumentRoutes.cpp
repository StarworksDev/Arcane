#include "TextEditor/Document/TextDocumentRoutes.hpp"

#include <Arcane/Text/Core/FileCodec.hpp>
#include <Arcane/Text/Core/Utf8.hpp>
#include "TextEditor/Document/TextFileIO.hpp"
#include "TextEditor/Document/TextSniff.hpp"

#include <Arcane/Base/Log.hpp>

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cstdint>
#include <limits>
#include <system_error>
#include <string>

namespace Arcane::Editor
{
    namespace
    {
        std::string Utf8Name(const std::filesystem::path& p)
        {
            const std::u8string u = p.filename().u8string();
            return std::string(reinterpret_cast<const char*>(u.data()), u.size());
        }
    }

    void RegisterTextDocumentRoutes(DocumentHost& host, TextRouteServices services)
    {
        host.SetPathCanonicalizer([](const std::filesystem::path& p)
        {
            if (std::optional<std::filesystem::path> c = CanonicalFilePath(p))
                return *c;
            std::error_code ec;
            const std::filesystem::path abs = std::filesystem::absolute(p, ec);
            return (ec ? p : abs).lexically_normal();
        });

        const TextDocumentServices docServices = services.document;
        const auto open = [docServices](const std::filesystem::path& p) -> std::unique_ptr<EditorDocument>
        {
            std::string error;
            std::unique_ptr<TextDocument> doc = TextDocument::Open(p, docServices, error);
            if (!doc)
                ARC_WARN("Text editor: {}", error);
            return doc;
        };

        for (const std::string_view ext : ExplicitTextExtensions())
            if (!host.HasDedicatedFactory(std::filesystem::path("x" + std::string(ext))))
                host.RegisterTextFactory(std::string(ext), open);   // a text route, not a dedicated editor (HasDedicatedFactory, TE2-19)

        host.SetFallbackFactory(
            [open](const std::filesystem::path& p) -> std::unique_ptr<EditorDocument>
            {
                const std::optional<std::string> head = ReadRangeShared(p, 0, kSniffBytes);
                if (!head)
                {
                    ARC_WARN("Text editor: '{}' could not be read", Utf8Name(p));
                    return nullptr;
                }
                if (SniffText(*head) == TextSniffResult::Binary)
                {
                    ARC_WARN("Text editor: '{}' looks binary (NUL bytes in its first 8 KB); Arcane has no editor for it",
                             Utf8Name(p));
                    return nullptr;
                }
                return open(p);
            },
            // C/C++ exclusion removed by TE7-9 (D15). Until then a C/C++ source is
            // not claimed: OpenPath / OpenAt return null for it, and the Problems
            // panel keeps sending a C++ row to EditorApp::OpenSourceAtLine.
            [](const std::filesystem::path& p) { return !IsCppSourcePath(p) && !IsKnownBinaryExtension(p); });

        if (services.resolveGuid)
            host.SetGuidResolver(services.resolveGuid);
    }

    PathAndPoint SplitPathAndPoint(std::string_view text)
    {
        std::string s(text);
        const auto takeNumber = [&](std::uint32_t& out) -> bool
        {
            const std::size_t colon = s.rfind(':');
            if (colon == std::string::npos || colon <= 1 || colon + 1 >= s.size())
                return false;   // none, or a drive letter's colon
            const std::string_view digits(s.data() + colon + 1, s.size() - colon - 1);
            if (!std::all_of(digits.begin(), digits.end(), [](unsigned char c) { return std::isdigit(c) != 0; }))
                return false;
            // R3-14: no exceptions on user input. An over-long number saturates (the row clamps later).
            std::uint32_t value = 0;
            const std::from_chars_result parsed = std::from_chars(digits.data(), digits.data() + digits.size(), value);
            if (parsed.ec == std::errc::result_out_of_range)
                value = std::numeric_limits<std::uint32_t>::max();
            else if (parsed.ec != std::errc{})
                return false;
            out = value;
            s.resize(colon);
            return true;
        };
        PathAndPoint r;
        std::uint32_t last = 0, previous = 0;
        if (takeNumber(last))
        {
            if (takeNumber(previous))
            {
                r.point.row = previous > 0 ? previous - 1 : 0;
                r.point.col = last > 0 ? last - 1 : 0;
            }
            else
                r.point.row = last > 0 ? last - 1 : 0;
        }
        r.path = std::filesystem::path(std::u8string(reinterpret_cast<const char8_t*>(s.data()), s.size()));
        return r;
    }

    Arcane::Text::Point CharColumnToByteColumn(const Arcane::Text::Rope& text, Arcane::Text::Point at)
    {
        const std::uint32_t row = std::min(at.row, text.LineCount() - 1);
        const std::string line = text.Substr(Arcane::Text::ByteRange{ text.LineStart(row), text.LineEnd(row) });
        std::size_t byte = 0;
        for (std::uint32_t c = 0; c < at.col && byte < line.size(); ++c)
            byte += std::max<std::size_t>(1, Arcane::Text::Utf8::DecodeAt(line, byte).length);   // an invalid byte counts as one
        return Arcane::Text::Point{ row, static_cast<std::uint32_t>(std::min(byte, line.size())) };
    }

    EditorDocument* OpenAtPathAndPoint(DocumentHost& host, const PathAndPoint& at)
    {
        EditorDocument* doc = host.OpenPath(at.path);   // arms the tab focus, like OpenAt
        if (!doc)
            return nullptr;
        if (auto* text = dynamic_cast<TextDocument*>(doc))
        {
            const Arcane::Text::Point bytes = CharColumnToByteColumn(text->Buffer().Text(), at.point);
            text->RevealPoint(bytes.row, bytes.col);   // GoTo + focus (TE2-19)
        }
        else
            doc->RevealPoint(at.point.row, at.point.col);
        return doc;
    }

    const char* TextEolId(Text::Eol eol)
    {
        switch (eol)
        {
        case Text::Eol::LF:   return "lf";
        case Text::Eol::CRLF: return "crlf";
        case Text::Eol::CR:   return "cr";
        }
        return "?";
    }

    Arcane::VerifyReport::TextDocumentFacts TextReportFacts(TextDocument& doc)
    {
        Arcane::VerifyReport::TextDocumentFacts f;
        const std::u8string generic = doc.CanonicalPath().generic_u8string();
        f.path.assign(reinterpret_cast<const char*>(generic.data()), generic.size());
        f.name = doc.Title();
        const Text::Rope& text = doc.Buffer().Text();
        f.lines = static_cast<std::uint32_t>(text.LineCount());
        f.encoding = std::string(Text::EncodingId(doc.Encoding()));   // "utf-8" | "utf-8-bom" | "utf-16le" | "utf-16be" | "windows-1252"
        f.eol = TextEolId(doc.Buffer().Eols().Dominant());
        f.dirty = doc.Dirty();
        f.readOnly = doc.ReadOnly();
        const Text::Point caret = text.OffsetToPoint(doc.Model().selections.Primary().head);
        f.caretRow = caret.row;
        f.caretCol = caret.col;
        f.firstVisibleRow = doc.View().Facts().firstVisibleRow;
        return f;
    }
}
