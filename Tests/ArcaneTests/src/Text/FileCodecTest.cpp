// FileCodec (text-editor spec s3.5, s11.1): every encoding, BOM and line-ending
// style -- mixed files and lone CR included -- loads and saves byte-identical;
// invalid and binary content stays raw and read-only; a one-character edit to a
// mixed file changes exactly that line's bytes.

#include <catch2/catch_test_macros.hpp>
#include <rapidcheck.h>
#include <rapidcheck/catch.h>

#include <Arcane/Text/Core/FileCodec.hpp>
#include <Arcane/Text/Core/TextBuffer.hpp>
#include <Arcane/Text/Core/Utf8.hpp>

#include <initializer_list>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

using namespace Arcane::Text;

namespace
{
    std::string S(std::initializer_list<char32_t> cps)
    {
        std::string out;
        for (const char32_t cp : cps) Utf8::Append(out, cp);
        return out;
    }

    std::string Utf16Bytes(const std::u16string& s, bool le)
    {
        std::string out;
        for (const char16_t u : s)
        {
            const char lo = static_cast<char>(u & 0xFF), hi = static_cast<char>(u >> 8);
            out.push_back(le ? lo : hi);
            out.push_back(le ? hi : lo);
        }
        return out;
    }

    struct Piece { std::string utf8; std::u16string utf16; std::string cp1252; bool in1252; };

    const std::vector<Piece>& Pieces()
    {
        static const std::vector<Piece> p = {
            { "a", u"a", "a", true },
            { " ", u" ", " ", true },
            { "\t", u"\t", "\t", true },
            { S({ 0xE9 }), u"\u00E9", std::string(1, static_cast<char>(0xE9)), true },
            { S({ 0x20AC }), u"\u20AC", std::string(1, static_cast<char>(0x80)), true },
            { S({ 0x65E5 }), u"\u65E5", "", false },
            { S({ 0x1F600 }), u"\U0001F600", "", false },
            { "\n", u"\n", "\n", true },
            { "\r\n", u"\r\n", "\r\n", true },
            { "\r", u"\r", "\r", true },
        };
        return p;
    }

    std::string Normalized(std::string s)
    {
        std::string out;
        for (std::size_t i = 0; i < s.size(); ++i)
        {
            if (s[i] == '\r')
            {
                out.push_back('\n');
                if (i + 1 < s.size() && s[i + 1] == '\n') ++i;
            }
            else out.push_back(s[i]);
        }
        return out;
    }
}

TEST_CASE("FileCodec: mixed line endings and a lone CR round-trip byte-identical", "[text-codec]")
{
    const std::string file = "one\r\ntwo\nthree\rfour\r\n";
    const DecodedText d = DecodeFile(file);
    CHECK(d.text == "one\ntwo\nthree\nfour\n");
    CHECK(d.encoding == TextEncoding::Utf8);
    CHECK(d.readOnly == ReadOnlyReason::None);
    CHECK(d.eols.Dominant() == Eol::CRLF);   // 2 CRLF, 1 LF, 1 CR
    CHECK(d.eols.StyleOf(1) == Eol::LF);
    CHECK(d.eols.StyleOf(2) == Eol::CR);
    CHECK(d.eols.IsMixed());
    const auto out = EncodeFile(Rope::FromUtf8(d.text, 8), d.eols, d.encoding);
    REQUIRE(out.has_value());
    CHECK(*out == file);
    CHECK(DecodeFile("a\r").eols.StyleOf(0) == Eol::CR);
    CHECK(DecodeFile("a\nb\r\n").eols.Dominant() == Eol::LF);   // tie: LF wins
    CHECK(DecodeFile("abc", { std::nullopt, Eol::CRLF }).eols.Dominant() == Eol::CRLF);   // no break: the default
}

TEST_CASE("FileCodec: every encoding round-trips byte-identical", "[text-codec]")
{
    rc::prop("decode -> encode == the file", [] {
        const auto enc = static_cast<TextEncoding>(*rc::gen::inRange(0, 5));
        std::string utf8, cp1252;
        std::u16string utf16;
        const auto n = *rc::gen::inRange<std::size_t>(0, 40);
        for (std::size_t i = 0; i < n; ++i)
        {
            const Piece& p = Pieces()[*rc::gen::inRange<std::size_t>(0, Pieces().size())];
            if (enc == TextEncoding::Windows1252 && !p.in1252) continue;
            utf8 += p.utf8;
            utf16 += p.utf16;
            cp1252 += p.cp1252;
        }
        std::string file;
        switch (enc)
        {
        case TextEncoding::Utf8: file = utf8; break;
        case TextEncoding::Utf8Bom: file = "\xEF\xBB\xBF" + utf8; break;
        case TextEncoding::Utf16LE: file = "\xFF\xFE" + Utf16Bytes(utf16, true); break;
        case TextEncoding::Utf16BE: file = "\xFE\xFF" + Utf16Bytes(utf16, false); break;
        case TextEncoding::Windows1252: file = cp1252; break;
        }
        DecodeOptions o;
        if (enc == TextEncoding::Windows1252) o.forced = TextEncoding::Windows1252;
        const DecodedText d = DecodeFile(file, o);
        RC_ASSERT(d.encoding == enc);
        RC_ASSERT(d.readOnly == ReadOnlyReason::None);
        RC_ASSERT(d.text == Normalized(utf8));
        const auto out = EncodeFile(Rope::FromUtf8(d.text, 8), d.eols, d.encoding);
        RC_ASSERT(out.has_value());
        RC_ASSERT(*out == file);
    });
}

TEST_CASE("FileCodec: invalid UTF-8 and binary files stay raw, read-only and byte-identical", "[text-codec]")
{
    rc::prop("raw bytes survive", [](const std::vector<unsigned char>& raw) {
        const std::string file(raw.begin(), raw.end());
        if (file.starts_with("\xEF\xBB\xBF") || file.starts_with("\xFF\xFE") || file.starts_with("\xFE\xFF")) return;
        const DecodedText d = DecodeFile(file);
        RC_ASSERT(d.encoding == TextEncoding::Utf8);
        const bool expectReadOnly = !Utf8::IsValid(file) || file.substr(0, 8192).find('\0') != std::string::npos;
        RC_ASSERT((d.readOnly != ReadOnlyReason::None) == expectReadOnly);
        const auto out = EncodeFile(Rope::FromUtf8(d.text, 8), d.eols, d.encoding);
        RC_ASSERT(out.has_value());
        RC_ASSERT(*out == file);
    });
    CHECK(DecodeFile(std::string("ab\0cd", 5)).readOnly == ReadOnlyReason::Binary);
    CHECK(DecodeFile(std::string(9000, 'a') + std::string(1, '\0')).readOnly == ReadOnlyReason::None);   // NUL past 8 KB
    CHECK(DecodeFile(std::string("caf\xE9", 4)).readOnly == ReadOnlyReason::InvalidUtf8);
}

TEST_CASE("FileCodec: UTF-16 lone surrogates are kept read-only; an odd length holds its stray byte", "[text-codec]")
{
    const std::string file = std::string("\xFF\xFE", 2) + Utf16Bytes(u"a", true) + std::string("\x00\xD8", 2) + Utf16Bytes(u"b", true);
    const DecodedText d = DecodeFile(file);
    CHECK(d.encoding == TextEncoding::Utf16LE);
    CHECK(d.readOnly == ReadOnlyReason::InvalidUtf16);
    CHECK(d.text == "a" + S({ 0xD800 }) + "b");
    const auto out = EncodeFile(Rope::FromUtf8(d.text, 8), d.eols, d.encoding);
    REQUIRE(out.has_value());
    CHECK(*out == file);
    CHECK(d.heldBytes == 0u);

    // FF FE 61 00 0A 00 62: "a\n" plus the first byte of the next unit (a writer
    // mid-write). It stays UTF-16LE and editable; the stray byte is held, so a
    // tail decoded later continues in UTF-16, never as UTF-8 with NULs (F2).
    const std::string odd("\xFF\xFE\x61\x00\x0A\x00\x62", 7);
    const DecodedText o = DecodeFile(odd);
    CHECK(o.encoding == TextEncoding::Utf16LE);
    CHECK(o.readOnly == ReadOnlyReason::None);
    CHECK(o.text == "a\n");
    CHECK(o.heldBytes == 1u);
    const auto oOut = EncodeFile(Rope::FromUtf8(o.text), o.eols, o.encoding);
    REQUIRE(oOut.has_value());
    CHECK(*oOut == odd.substr(0, odd.size() - o.heldBytes));   // the decoded prefix round-trips
    // The completing byte arrives as a BOM-less fragment that starts at the held byte.
    const DecodedText rest = DecodeFragment(std::string("\x62\x00", 2), TextEncoding::Utf16LE, Eol::LF);
    CHECK(rest.text == "b");
    const DecodedText be = DecodeFile(std::string("\xFE\xFF\x00\x61\x00", 5));
    CHECK(be.encoding == TextEncoding::Utf16BE);
    CHECK(be.text == "a");
    CHECK(be.heldBytes == 1u);
}

TEST_CASE("FileCodec: a forced encoding other than UTF-8 or Windows-1252 is ignored and detection runs", "[text-codec]")
{
    const std::string wide = std::string("\xFF\xFE", 2) + Utf16Bytes(u"hi\n", true);
    const DecodedText w = DecodeFile(wide, { TextEncoding::Utf16BE, Eol::LF });
    CHECK(w.encoding == TextEncoding::Utf16LE);   // the BOM decides, not the ignored value
    CHECK(w.text == "hi\n");
    const std::string bom = std::string("\xEF\xBB\xBF", 3) + "x";
    CHECK(DecodeFile(bom, { TextEncoding::Utf16LE, Eol::LF }).encoding == TextEncoding::Utf8Bom);
    CHECK(DecodeFile(bom, { TextEncoding::Utf16LE, Eol::LF }).text == "x");
    CHECK(DecodeFile(bom, { TextEncoding::Utf8Bom, Eol::LF }).encoding == TextEncoding::Utf8Bom);
    CHECK(DecodeFile(wide, { TextEncoding::Utf8Bom, Eol::LF }).encoding == TextEncoding::Utf16LE);
    // The two real choices still apply: UTF-8 keeps its own BOM detection and reads
    // a UTF-16 BOM file as raw bytes; Windows-1252 decodes every byte.
    CHECK(DecodeFile(bom, { TextEncoding::Utf8, Eol::LF }).encoding == TextEncoding::Utf8Bom);
    CHECK(DecodeFile(wide, { TextEncoding::Utf8, Eol::LF }).encoding == TextEncoding::Utf8);
    CHECK(DecodeFile(wide, { TextEncoding::Windows1252, Eol::LF }).encoding == TextEncoding::Windows1252);
}

TEST_CASE("FileCodec: a lone CR row followed by an empty LF row keeps both lines", "[text-codec]")
{
    EolMap eols(Eol::LF);
    eols.SetStyle(0, Eol::CR);   // "a" ends in CR, the empty row in LF, then "b"
    const auto out = EncodeFile(Rope::FromUtf8("a\n\nb"), eols, TextEncoding::Utf8);
    REQUIRE(out.has_value());
    CHECK(*out == "a\r\r\nb");   // not "a\r\nb", which reads back as ONE CRLF break
    CHECK(DecodeFile(*out).text == "a\n\nb");
    const auto wide = EncodeFile(Rope::FromUtf8("a\n\nb"), eols, TextEncoding::Utf16LE);
    REQUIRE(wide.has_value());
    CHECK(DecodeFile(*wide).text == "a\n\nb");
    // A CR row followed by a NON-empty LF row is written as it is.
    CHECK(*EncodeFile(Rope::FromUtf8("a\nc\nb"), eols, TextEncoding::Utf8) == "a\rc\nb");

    // The edit that produces it: Enter at the start of the row after a CR row in an LF file.
    const DecodedText d = DecodeFile("x\na\rb\n");
    TextBuffer buf(Rope::FromUtf8(d.text), d.eols);
    SelectionSet s;
    buf.BeginTransaction(s);
    buf.Edit(std::vector<EditOp>{ { { 4, 4 }, "\n" } });   // before "b"
    buf.EndTransaction(s);
    const auto saved = EncodeFile(buf.Text(), buf.Eols(), d.encoding);
    REQUIRE(saved.has_value());
    CHECK(*saved == "x\na\r\r\nb\n");
    CHECK(DecodeFile(*saved).text == buf.Text().ToString());   // four lines, none lost

    rc::prop("encode -> decode keeps every line, whatever the styles", [] {
        static const Eol styles[] = { Eol::LF, Eol::CRLF, Eol::CR };
        const Eol dominant = styles[*rc::gen::inRange(0, 3)];
        EolMap map(dominant);
        std::string text;
        const auto rows = *rc::gen::inRange(1, 12);
        for (int r = 0; r < rows; ++r)
        {
            text.append(*rc::gen::inRange<std::size_t>(0, 3), 'a');   // empty rows are common
            if (r + 1 < rows)
            {
                text.push_back('\n');
                map.SetStyle(static_cast<std::uint32_t>(r), styles[*rc::gen::inRange(0, 3)]);
            }
        }
        const auto out = EncodeFile(Rope::FromUtf8(text), map, TextEncoding::Utf8);
        RC_ASSERT(out.has_value());
        RC_ASSERT(DecodeFile(*out).text == text);
    });
}

TEST_CASE("FileCodec: Windows-1252 maps every byte, undefined ones to C1, and unlocks binary-looking files", "[text-codec]")
{
    const std::string undefinedBytes = std::string("\x81\x8D\x8F\x90\x9D", 5);
    const DecodedText d = DecodeFile(undefinedBytes, { TextEncoding::Windows1252, Eol::LF });
    CHECK(d.text == S({ 0x81, 0x8D, 0x8F, 0x90, 0x9D }));
    CHECK(*EncodeFile(Rope::FromUtf8(d.text), d.eols, TextEncoding::Windows1252) == undefinedBytes);
    const DecodedText nul = DecodeFile(std::string("a\0b", 3), { TextEncoding::Windows1252, Eol::LF });
    CHECK(nul.readOnly == ReadOnlyReason::None);
    CHECK(nul.encoding == TextEncoding::Windows1252);
}

TEST_CASE("FileCodec: encoding refuses what the target cannot hold, naming the place", "[text-codec]")
{
    const auto out = EncodeFile(Rope::FromUtf8("ok\n" + S({ 0x65E5 })), EolMap{}, TextEncoding::Windows1252);
    REQUIRE_FALSE(out.has_value());
    CHECK(out.error().row == 1u);
    CHECK(out.error().byteCol == 0u);
    CHECK(out.error().value == 0x65E5u);
    CHECK_FALSE(out.error().message.empty());
    const auto bad = EncodeFile(Rope::FromUtf8(std::string("a\xFF", 2)), EolMap{}, TextEncoding::Utf16LE);
    REQUIRE_FALSE(bad.has_value());
    CHECK(bad.error().value == 0xFFu);
    CHECK(bad.error().byteCol == 1u);
}

TEST_CASE("FileCodec: a one-character edit to a mixed file changes exactly that line's bytes", "[text-codec]")
{
    rc::prop("replace one byte / insert one break -> the file differs only there", [] {
        static const char* const styles[] = { "\n", "\r\n", "\r" };
        std::string file;
        std::vector<std::size_t> rowStart;   // file offset of each row
        std::vector<std::size_t> rowLength;
        const auto rows = *rc::gen::inRange(1, 20);
        bool prevCr = false;
        for (int r = 0; r < rows; ++r)
        {
            rowStart.push_back(file.size());
            const auto len = *rc::gen::inRange<std::size_t>(0, 6);
            for (std::size_t i = 0; i < len; ++i) file.push_back(static_cast<char>('a' + *rc::gen::inRange(0, 3)));
            rowLength.push_back(len);
            if (r + 1 < rows || *rc::gen::inRange(0, 2) == 0)
            {
                int style = *rc::gen::inRange(0, 3);
                if (style == 0 && len == 0 && prevCr) style = 1;   // a CR then an LF would read back as one CRLF break
                file += styles[style];
                prevCr = style == 2;
            }
        }
        std::vector<int> candidates;
        for (int r = 0; r < rows; ++r) if (rowLength[r] > 0) candidates.push_back(r);
        if (candidates.empty()) return;
        const int row = candidates[*rc::gen::inRange<std::size_t>(0, candidates.size())];
        const auto col = *rc::gen::inRange<std::size_t>(0, rowLength[row]);

        const DecodedText d = DecodeFile(file);
        TextBuffer buf(Rope::FromUtf8(d.text, 8), d.eols);
        const ByteOffset at = buf.Text().LineStart(static_cast<std::uint32_t>(row)) + col;
        SelectionSet s;
        buf.BeginTransaction(s);
        buf.Edit(std::vector<EditOp>{ { { at, at + 1 }, "Z" } });
        buf.EndTransaction(s);
        std::string expected = file;
        expected[rowStart[row] + col] = 'Z';
        const auto out = EncodeFile(buf.Text(), buf.Eols(), d.encoding);
        RC_ASSERT(out.has_value());
        RC_ASSERT(*out == expected);

        TextBuffer buf2(Rope::FromUtf8(d.text, 8), d.eols);
        buf2.BeginTransaction(s);
        buf2.Edit(std::vector<EditOp>{ { { at, at }, "\n" } });
        buf2.EndTransaction(s);
        std::string expected2 = file;
        // An LF break inserted on an empty row right after a lone-CR break is written
        // as CRLF so the line survives a reload (finding 1.9).
        const bool afterLoneCr = col == 0 && row > 0 && file[rowStart[row] - 1] == '\r';
        const std::string_view inserted = (afterLoneCr && d.eols.Dominant() == Eol::LF) ? std::string_view("\r\n") : EolMap::Bytes(d.eols.Dominant());
        expected2.insert(rowStart[row] + col, inserted);
        const auto out2 = EncodeFile(buf2.Text(), buf2.Eols(), d.encoding);
        RC_ASSERT(out2.has_value());
        RC_ASSERT(*out2 == expected2);
    });
}

TEST_CASE("FileCodec: encoding ids are stable, round-trip, and parse case-insensitively", "[text-codec]")
{
    static_assert(!EncodingHasBom(TextEncoding::Utf8));
    static_assert(EncodingHasBom(TextEncoding::Utf8Bom));
    static_assert(EncodingHasBom(TextEncoding::Utf16LE));
    static_assert(EncodingHasBom(TextEncoding::Utf16BE));
    static_assert(!EncodingHasBom(TextEncoding::Windows1252));

    struct Row { TextEncoding encoding; std::string_view id; };
    const Row rows[] = {
        { TextEncoding::Utf8, "utf-8" },
        { TextEncoding::Utf8Bom, "utf-8-bom" },
        { TextEncoding::Utf16LE, "utf-16le" },
        { TextEncoding::Utf16BE, "utf-16be" },
        { TextEncoding::Windows1252, "windows-1252" },
    };
    for (const Row& r : rows)
    {
        INFO("id " << std::string(r.id));
        CHECK(EncodingId(r.encoding) == r.id);
        const std::optional<TextEncoding> back = EncodingFromId(EncodingId(r.encoding));
        REQUIRE(back.has_value());
        CHECK(*back == r.encoding);
    }
    CHECK(EncodingFromId("UTF-8") == TextEncoding::Utf8);
    CHECK(EncodingFromId("Windows-1252") == TextEncoding::Windows1252);
    CHECK(EncodingFromId("UTF-16LE") == TextEncoding::Utf16LE);
    CHECK_FALSE(EncodingFromId("latin-1").has_value());
    CHECK_FALSE(EncodingFromId("utf8").has_value());   // ids are exact apart from case
    CHECK_FALSE(EncodingFromId("").has_value());
}

TEST_CASE("FileCodec: DecodeFragment decodes BOM-less bytes in a known encoding", "[text-codec]")
{
    // A BOM-less UTF-16LE tail with CRLF breaks: '\n' text, CRLF dominant, the LF row an exception.
    const DecodedText le = DecodeFragment(Utf16Bytes(u"a\r\nb\r\nc\n", true), TextEncoding::Utf16LE, Eol::LF);
    CHECK(le.text == "a\nb\nc\n");
    CHECK(le.encoding == TextEncoding::Utf16LE);
    CHECK(le.readOnly == ReadOnlyReason::None);
    CHECK(le.eols.Dominant() == Eol::CRLF);
    CHECK(le.eols.StyleOf(2) == Eol::LF);
    const DecodedText be = DecodeFragment(Utf16Bytes(u"x\r\n", false), TextEncoding::Utf16BE, Eol::LF);
    CHECK(be.text == "x\n");
    CHECK(be.eols.Dominant() == Eol::CRLF);
    // A fragment is never sniffed for a BOM: FF FE here is the character U+FEFF, not a marker.
    const DecodedText zw = DecodeFragment(Utf16Bytes(u"\uFEFFz", true), TextEncoding::Utf16LE, Eol::LF);
    CHECK(zw.text == S({ 0xFEFF }) + "z");

    // A lone surrogate becomes WTF-8 and makes the content read-only.
    const std::string lone = Utf16Bytes(u"a", true) + std::string("\x00\xD8", 2) + Utf16Bytes(u"b", true);
    const DecodedText ls = DecodeFragment(lone, TextEncoding::Utf16LE, Eol::LF);
    CHECK(ls.text == "a" + S({ 0xD800 }) + "b");
    CHECK(ls.readOnly == ReadOnlyReason::InvalidUtf16);

    // Windows-1252 maps every one of the 256 bytes, and the result encodes back byte-identical.
    std::string all;
    for (int b = 0; b < 256; ++b) all.push_back(static_cast<char>(b));
    const DecodedText w = DecodeFragment(all, TextEncoding::Windows1252, Eol::LF);
    CHECK(w.encoding == TextEncoding::Windows1252);
    CHECK(w.readOnly == ReadOnlyReason::None);   // the NUL byte is a character in 1252
    CHECK(w.text.find(S({ 0x20AC })) != std::string::npos);   // 0x80
    CHECK(w.text.find(S({ 0x0081 })) != std::string::npos);   // undefined -> C1
    CHECK(w.text.find(S({ 0x00E9 })) != std::string::npos);   // 0xE9
    const auto wOut = EncodeFile(Rope::FromUtf8(w.text), w.eols, TextEncoding::Windows1252);
    REQUIRE(wOut.has_value());
    CHECK(*wOut == all);

    // UTF-8 keeps an invalid byte raw and reports it; a leading EF BB BF is text, not a BOM.
    const std::string bad = std::string("ok", 2) + std::string(1, static_cast<char>(0xFF)) + "\n";
    const DecodedText u = DecodeFragment(bad, TextEncoding::Utf8, Eol::LF);
    CHECK(u.text == bad);
    CHECK(u.encoding == TextEncoding::Utf8);
    CHECK(u.readOnly == ReadOnlyReason::InvalidUtf8);
    const std::string bomLike = std::string("\xEF\xBB\xBF", 3) + "x";
    const DecodedText kept = DecodeFragment(bomLike, TextEncoding::Utf8Bom, Eol::LF);
    CHECK(kept.text == bomLike);
    CHECK(kept.encoding == TextEncoding::Utf8Bom);
    CHECK(kept.readOnly == ReadOnlyReason::None);

    // No break: the caller's default style (TE2-17 passes the buffer's dominant style).
    CHECK(DecodeFragment("abc", TextEncoding::Utf8, Eol::CRLF).eols.Dominant() == Eol::CRLF);
    // Same folding as DecodeFile, lone CR included.
    const DecodedText mixed = DecodeFragment("p\rq\r\nr\n", TextEncoding::Utf8, Eol::LF);
    CHECK(mixed.text == DecodeFile("p\rq\r\nr\n").text);
    CHECK(mixed.eols == DecodeFile("p\rq\r\nr\n").eols);
}
