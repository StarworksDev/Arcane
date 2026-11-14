// Text editor TE2-21: what the verify report says about an open text document.
#include <catch2/catch_test_macros.hpp>

#include "TextEditor/Document/TextDocumentRoutes.hpp"

#include <filesystem>
#include <fstream>
#include <string>

using namespace Arcane::Editor;

TEST_CASE("text report facts: EOL ids, encoding ids, lines, caret, flags", "[text-doc]")
{
    CHECK(std::string(TextEolId(Arcane::Text::Eol::LF)) == "lf");
    CHECK(std::string(TextEolId(Arcane::Text::Eol::CRLF)) == "crlf");
    CHECK(std::string(TextEolId(Arcane::Text::Eol::CR)) == "cr");

    const std::filesystem::path p = std::filesystem::temp_directory_path() / "arcane-te2-facts.md";
    std::ofstream(p, std::ios::binary) << "a\r\nbb\r\nccc\r\n";
    {
        std::string error;
        auto doc = TextDocument::Open(p, {}, error);
        INFO(error);
        REQUIRE(doc != nullptr);
        doc->GoTo(Arcane::Text::Point{ 1, 1 });
        const Arcane::VerifyReport::TextDocumentFacts f = TextReportFacts(*doc);
        CHECK(f.name == "arcane-te2-facts.md");
        CHECK(f.path.ends_with("arcane-te2-facts.md"));
        CHECK(f.path.find('\\') == std::string::npos);    // generic separators
        CHECK(f.lines == 4u);
        CHECK(f.encoding == "utf-8");                     // Text::EncodingId(TextEncoding::Utf8)
        CHECK(f.eol == "crlf");
        CHECK(f.caretRow == 1u);
        CHECK(f.caretCol == 1u);
        CHECK_FALSE(f.dirty);
        CHECK_FALSE(f.readOnly);
    }

    // A UTF-8 BOM is part of the encoding itself (TextEncoding::Utf8Bom): there is no separate bom flag.
    const std::filesystem::path bomPath = std::filesystem::temp_directory_path() / "arcane-te2-facts-bom.txt";
    std::ofstream(bomPath, std::ios::binary) << "\xEF\xBB\xBFhi\n";
    {
        std::string error;
        auto doc = TextDocument::Open(bomPath, {}, error);
        INFO(error);
        REQUIRE(doc != nullptr);
        CHECK(doc->Encoding() == Arcane::Text::TextEncoding::Utf8Bom);
        const Arcane::VerifyReport::TextDocumentFacts f = TextReportFacts(*doc);
        CHECK(f.encoding == "utf-8-bom");
        CHECK(f.eol == "lf");
        CHECK(f.lines == 2u);
    }
    std::filesystem::remove(p);
    std::filesystem::remove(bomPath);
}
