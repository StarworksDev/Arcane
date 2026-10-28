#include <Arcane/Text/Core/FileCodec.hpp>

#include <Arcane/Text/Core/Utf8.hpp>

#include <Arcane/Core/Constant.hpp>

#include <algorithm>
#include <cassert>
#include <format>
#include <vector>

namespace Arcane::Text
{
    namespace
    {
        ARC_CONSTANT("the spec's binary sniff window: NUL bytes in the first 8 KB mean binary (text-editor spec s3.5)")
        constexpr std::size_t kBinarySniffBytes = 8192;

        // Windows-1252 bytes 0x80..0x9F. The five the code page leaves undefined
        // (81 8D 8F 90 9D) map to the C1 control of the same value, as
        // MultiByteToWideChar does, so every byte round-trips.
        ARC_CONSTANT("character-set table: Windows-1252 0x80..0x9F, a published code page -- not a tunable")
        constexpr char16_t kCp1252High[32] = {
            0x20AC, 0x0081, 0x201A, 0x0192, 0x201E, 0x2026, 0x2020, 0x2021, 0x02C6, 0x2030, 0x0160, 0x2039, 0x0152, 0x008D, 0x017D, 0x008F,
            0x0090, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014, 0x02DC, 0x2122, 0x0161, 0x203A, 0x0153, 0x009D, 0x017E, 0x0178,
        };

        unsigned char U8(char c) noexcept { return static_cast<unsigned char>(c); }

        std::optional<unsigned char> ToCp1252(char32_t cp) noexcept
        {
            if (cp < 0x80 || (cp >= 0xA0 && cp <= 0xFF)) return static_cast<unsigned char>(cp);
            for (std::size_t i = 0; i < 32; ++i)
                if (kCp1252High[i] == cp) return static_cast<unsigned char>(0x80 + i);
            return std::nullopt;
        }

        // File-local: the encoding's name inside EncodeError messages. The
        // identity string is EncodingId; the UI label is Editor::EncodingLabel.
        const char* EncodingDisplayName(TextEncoding e) noexcept
        {
            switch (e)
            {
            case TextEncoding::Utf16LE: return "UTF-16 LE";
            case TextEncoding::Utf16BE: return "UTF-16 BE";
            case TextEncoding::Windows1252: return "Windows-1252";
            case TextEncoding::Utf8Bom: return "UTF-8 with BOM";
            default: return "UTF-8";
            }
        }

        char AsciiLower(char c) noexcept { return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c; }

        // Every byte -> its Windows-1252 code point, appended as UTF-8.
        void AppendCp1252(std::string_view bytes, std::string& out)
        {
            out.reserve(out.size() + bytes.size() + bytes.size() / 8);
            for (const char c : bytes)
            {
                const unsigned char b = U8(c);
                Utf8::Append(out, (b < 0x80 || b >= 0xA0) ? char32_t(b) : char32_t(kCp1252High[b - 0x80]));
            }
        }

        // The UTF-8 rules: raw bytes kept; invalid -> InvalidUtf8, else a NUL in the sniff window -> Binary.
        ReadOnlyReason Utf8Reason(std::string_view utf8) noexcept
        {
            if (!Utf8::IsValid(utf8)) return ReadOnlyReason::InvalidUtf8;
            if (LooksBinary(utf8)) return ReadOnlyReason::Binary;
            return ReadOnlyReason::None;
        }

        // UTF-16 code units -> UTF-8; a lone surrogate becomes WTF-8. Returns false when one was seen.
        bool DecodeUtf16(std::string_view body, bool le, std::string& out)
        {
            const auto unit = [&](std::size_t k) -> char16_t {
                const unsigned a = U8(body[k]), b = U8(body[k + 1]);
                return static_cast<char16_t>(le ? (a | (b << 8)) : ((a << 8) | b));
            };
            bool clean = true;
            out.reserve(body.size());
            for (std::size_t i = 0; i < body.size(); i += 2)
            {
                const char16_t u = unit(i);
                if (u >= 0xD800 && u <= 0xDBFF && i + 3 < body.size())
                {
                    const char16_t v = unit(i + 2);
                    if (v >= 0xDC00 && v <= 0xDFFF)
                    {
                        Utf8::Append(out, 0x10000 + ((char32_t(u) - 0xD800) << 10) + (char32_t(v) - 0xDC00));
                        i += 2;
                        continue;
                    }
                }
                if (u >= 0xD800 && u <= 0xDFFF) clean = false;
                Utf8::Append(out, u);
            }
            return clean;
        }
    }

    bool LooksBinary(std::string_view bytes) noexcept
    {
        return bytes.substr(0, kBinarySniffBytes).find('\0') != std::string_view::npos;
    }

    std::pair<std::string, EolMap> SplitLineEndings(std::string_view s, Eol defaultEol)
    {
        if (s.find('\r') == std::string_view::npos)   // the common case: LF only (or no break)
        {
            const bool anyBreak = s.find('\n') != std::string_view::npos;
            return { std::string(s), EolMap(anyBreak ? Eol::LF : defaultEol) };
        }
        std::string text;
        text.reserve(s.size());
        std::vector<Eol> styles;
        std::size_t counts[3] = {};
        for (std::size_t i = 0; i < s.size(); ++i)
        {
            const char c = s[i];
            if (c == '\r')
            {
                const bool crlf = i + 1 < s.size() && s[i + 1] == '\n';
                styles.push_back(crlf ? Eol::CRLF : Eol::CR);
                if (crlf) ++i;
                text.push_back('\n');
            }
            else if (c == '\n')
            {
                styles.push_back(Eol::LF);
                text.push_back('\n');
            }
            else
            {
                text.push_back(c);
            }
        }
        for (const Eol e : styles) ++counts[static_cast<std::size_t>(e)];
        Eol dominant = defaultEol;
        if (!styles.empty())
        {
            dominant = Eol::LF;
            if (counts[1] > counts[static_cast<std::size_t>(dominant)]) dominant = Eol::CRLF;
            if (counts[2] > counts[static_cast<std::size_t>(dominant)]) dominant = Eol::CR;
        }
        EolMap map(dominant);
        for (std::size_t row = 0; row < styles.size(); ++row) map.SetStyle(static_cast<std::uint32_t>(row), styles[row]);
        return { std::move(text), std::move(map) };
    }

    DecodedText DecodeFile(std::string_view bytes, const DecodeOptions& options)
    {
        DecodedText out;
        std::string utf8;
        // Only the two Reopen with Encoding choices force anything; any other
        // value is the same as none, so detection runs (spec s3.5).
        const std::optional<TextEncoding> forced =
            (options.forced == TextEncoding::Utf8 || options.forced == TextEncoding::Windows1252) ? options.forced : std::nullopt;
        if (forced == TextEncoding::Windows1252)
        {
            out.encoding = TextEncoding::Windows1252;
            AppendCp1252(bytes, utf8);
        }
        else if (!forced && bytes.size() >= 2 && (bytes.starts_with("\xFF\xFE") || bytes.starts_with("\xFE\xFF")))
        {
            const bool le = U8(bytes[0]) == 0xFF;
            std::string_view body = bytes.substr(2);
            out.encoding = le ? TextEncoding::Utf16LE : TextEncoding::Utf16BE;
            if (body.size() % 2 != 0)
            {
                // A writer mid-unit (a growing UTF-16 log): decode the complete
                // units and HOLD the stray byte; the caller syncs to size - 1, so
                // the next append starts at that byte and completes the unit.
                body.remove_suffix(1);
                out.heldBytes = 1;
            }
            if (!DecodeUtf16(body, le, utf8)) out.readOnly = ReadOnlyReason::InvalidUtf16;
        }
        else
        {
            std::string_view body = bytes;   // no forced value, or forced Utf8: a UTF-8 BOM is still detected
            if (body.starts_with("\xEF\xBB\xBF"))
            {
                out.encoding = TextEncoding::Utf8Bom;
                body.remove_prefix(3);
            }
            utf8.assign(body);
            out.readOnly = Utf8Reason(utf8);
        }
        auto [text, eols] = SplitLineEndings(utf8, options.defaultEol);
        out.text = std::move(text);
        out.eols = std::move(eols);
        return out;
    }

    DecodedText DecodeFragment(std::string_view bytes, TextEncoding encoding, Eol defaultEol)
    {
        DecodedText out;
        out.encoding = encoding;
        std::string utf8;
        switch (encoding)
        {
        case TextEncoding::Utf8:
        case TextEncoding::Utf8Bom:
            utf8.assign(bytes);   // BOM-less by contract: a leading EF BB BF is the character U+FEFF
            out.readOnly = Utf8Reason(utf8);
            break;
        case TextEncoding::Utf16LE:
        case TextEncoding::Utf16BE:
        {
            std::string_view body = bytes;
            bool clean = true;
            if (body.size() % 2 != 0)
            {
                assert(false && "DecodeFragment: pass complete UTF-16 units only (CompleteTailLength)");
                body.remove_suffix(1);
                clean = false;
            }
            if (!DecodeUtf16(body, encoding == TextEncoding::Utf16LE, utf8)) clean = false;
            if (!clean) out.readOnly = ReadOnlyReason::InvalidUtf16;
            break;
        }
        case TextEncoding::Windows1252:
            AppendCp1252(bytes, utf8);
            break;
        }
        auto [text, eols] = SplitLineEndings(utf8, defaultEol);
        out.text = std::move(text);
        out.eols = std::move(eols);
        return out;
    }

    std::string_view EncodingId(TextEncoding e) noexcept
    {
        switch (e)
        {
        case TextEncoding::Utf8Bom: return "utf-8-bom";
        case TextEncoding::Utf16LE: return "utf-16le";
        case TextEncoding::Utf16BE: return "utf-16be";
        case TextEncoding::Windows1252: return "windows-1252";
        case TextEncoding::Utf8: break;
        }
        return "utf-8";
    }

    std::optional<TextEncoding> EncodingFromId(std::string_view id) noexcept
    {
        const TextEncoding all[] = { TextEncoding::Utf8, TextEncoding::Utf8Bom, TextEncoding::Utf16LE,
                                     TextEncoding::Utf16BE, TextEncoding::Windows1252 };
        for (const TextEncoding e : all)
        {
            const std::string_view known = EncodingId(e);
            if (known.size() == id.size() &&
                std::equal(known.begin(), known.end(), id.begin(), [](char a, char b) { return a == AsciiLower(b); }))
                return e;
        }
        return std::nullopt;
    }

    std::expected<std::string, EncodeError> EncodeFile(const Rope& text, const EolMap& eols, TextEncoding encoding)
    {
        const bool utf16 = encoding == TextEncoding::Utf16LE || encoding == TextEncoding::Utf16BE;
        const bool raw = encoding == TextEncoding::Utf8 || encoding == TextEncoding::Utf8Bom;
        std::string out;
        out.reserve(static_cast<std::size_t>(text.Size()) + 16);
        if (encoding == TextEncoding::Utf8Bom) out += "\xEF\xBB\xBF";
        if (encoding == TextEncoding::Utf16LE) out += "\xFF\xFE";
        if (encoding == TextEncoding::Utf16BE) out += "\xFE\xFF";

        std::uint32_t row = 0, col = 0;
        bool prevBreakCr = false;   // the last break written was a lone CR
        std::optional<EncodeError> error;
        const auto unit16 = [&](char16_t u) {
            const char lo = static_cast<char>(u & 0xFF), hi = static_cast<char>(u >> 8);
            out.push_back(encoding == TextEncoding::Utf16LE ? lo : hi);
            out.push_back(encoding == TextEncoding::Utf16LE ? hi : lo);
        };
        const auto lineBreak = [&] {
            Eol style = eols.StyleOf(row);
            // A lone CR, an empty row, then an LF would read back as ONE CRLF
            // break and lose a line: write that LF as CRLF ("\r" + "\r\n").
            if (style == Eol::LF && col == 0 && prevBreakCr) style = Eol::CRLF;
            for (const char c : EolMap::Bytes(style))
            {
                if (utf16) unit16(static_cast<char16_t>(c));
                else out.push_back(c);
            }
            prevBreakCr = style == Eol::CR;
            ++row;
            col = 0;
        };
        const auto fail = [&](std::uint32_t value, std::string what) {
            error = EncodeError{ row, col, value, std::format("{} at line {}, byte {} cannot be saved as {}", what, row + 1, col + 1,
                                                              EncodingDisplayName(encoding)) };
        };
        // Consumes whole units of s; leaves an incomplete trailing sequence for the next chunk unless `last`.
        const auto consume = [&](std::string_view s, bool last) -> std::size_t {
            std::size_t i = 0;
            while (i < s.size() && !error)
            {
                if (s[i] == '\n')
                {
                    lineBreak();
                    ++i;
                    continue;
                }
                if (raw)
                {
                    const std::size_t nl = s.find('\n', i);
                    const std::size_t end = nl == std::string_view::npos ? s.size() : nl;
                    out.append(s.substr(i, end - i));
                    col += static_cast<std::uint32_t>(end - i);
                    i = end;
                    continue;
                }
                const std::string_view rest = s.substr(i);
                if (!last && Utf8::IsIncompletePrefix(rest)) break;
                if (utf16 && U8(rest[0]) == 0xED && rest.size() >= 2 && U8(rest[1]) >= 0xA0 && U8(rest[1]) <= 0xBF)
                {
                    // WTF-8 surrogate (DecodeFile's lone-surrogate form) -> the same UTF-16 unit.
                    if (rest.size() < 3 && !last) break;
                    if (rest.size() >= 3 && Utf8::IsContinuation(U8(rest[2])))
                    {
                        unit16(static_cast<char16_t>(0xD000 | ((U8(rest[1]) & 0x3F) << 6) | (U8(rest[2]) & 0x3F)));
                        i += 3;
                        col += 3;
                        continue;
                    }
                }
                const Utf8::Unit u = Utf8::DecodeAt(s, i);
                if (!u.valid)
                {
                    fail(U8(s[i]), std::format("Byte 0x{:02X}", U8(s[i])));
                    break;
                }
                if (encoding == TextEncoding::Windows1252)
                {
                    const std::optional<unsigned char> b = ToCp1252(u.cp);
                    if (!b)
                    {
                        fail(static_cast<std::uint32_t>(u.cp), std::format("U+{:04X}", static_cast<std::uint32_t>(u.cp)));
                        break;
                    }
                    out.push_back(static_cast<char>(*b));
                }
                else if (u.cp >= 0x10000)
                {
                    const char32_t v = u.cp - 0x10000;
                    unit16(static_cast<char16_t>(0xD800 + (v >> 10)));
                    unit16(static_cast<char16_t>(0xDC00 + (v & 0x3FF)));
                }
                else
                {
                    unit16(static_cast<char16_t>(u.cp));
                }
                i += u.length;
                col += u.length;
            }
            return i;
        };

        std::string carry;
        text.ForEachChunkWhile({ 0, text.Size() }, [&](std::string_view chunk) {
            if (carry.empty())
            {
                const std::size_t used = consume(chunk, false);
                carry.assign(chunk.substr(used));
            }
            else
            {
                carry.append(chunk);
                const std::size_t used = consume(carry, false);
                carry.erase(0, used);
            }
            return !error;
        });
        if (!error && !carry.empty()) consume(carry, true);
        if (error) return std::unexpected(std::move(*error));
        return out;
    }
}
