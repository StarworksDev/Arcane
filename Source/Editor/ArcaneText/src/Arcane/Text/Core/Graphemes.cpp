#include <Arcane/Text/Core/Graphemes.hpp>

#include <Arcane/Text/Core/Utf8.hpp>

#include <Arcane/Core/Constant.hpp>

#include <algorithm>
#include <iterator>
#include <optional>
#include <string>

namespace Arcane::Text
{
    namespace
    {
        ARC_CONSTANT("Unicode data: UAX #29 Control (Unicode 15.1, CR/LF handled separately) -- a published standard, not a tunable")
        constexpr CodePointRange kControl[] = {
            { 0x0000, 0x0009 }, { 0x000B, 0x000C }, { 0x000E, 0x001F }, { 0x007F, 0x009F }, { 0x00AD, 0x00AD },
            { 0x061C, 0x061C }, { 0x180E, 0x180E }, { 0x200B, 0x200B }, { 0x200E, 0x200F }, { 0x2028, 0x202E },
            { 0x2060, 0x206F }, { 0xFEFF, 0xFEFF }, { 0xFFF0, 0xFFFB }, { 0xE0000, 0xE001F }, { 0xE0080, 0xE00FF },
            { 0xE01F0, 0xE0FFF },
        };

        ARC_CONSTANT("Unicode data: UAX #29 Extend subset (Grapheme_Extend + emoji modifiers, Unicode 15.1) -- a published standard, not a tunable")
        constexpr CodePointRange kExtend[] = {
            { 0x0300, 0x036F }, { 0x0483, 0x0489 }, { 0x0591, 0x05BD }, { 0x05BF, 0x05BF }, { 0x05C1, 0x05C2 },
            { 0x05C4, 0x05C5 }, { 0x05C7, 0x05C7 }, { 0x0610, 0x061A }, { 0x064B, 0x065F }, { 0x0670, 0x0670 },
            { 0x06D6, 0x06DC }, { 0x06DF, 0x06E4 }, { 0x06E7, 0x06E8 }, { 0x06EA, 0x06ED }, { 0x0711, 0x0711 },
            { 0x0730, 0x074A }, { 0x07A6, 0x07B0 }, { 0x07EB, 0x07F3 }, { 0x07FD, 0x07FD }, { 0x0816, 0x0819 },
            { 0x081B, 0x0823 }, { 0x0825, 0x0827 }, { 0x0829, 0x082D }, { 0x0859, 0x085B }, { 0x0898, 0x089F },
            { 0x08CA, 0x08E1 }, { 0x08E3, 0x0902 }, { 0x093A, 0x093A }, { 0x093C, 0x093C }, { 0x0941, 0x0948 },
            { 0x094D, 0x094D }, { 0x0951, 0x0957 }, { 0x0962, 0x0963 }, { 0x0981, 0x0981 }, { 0x09BC, 0x09BC },
            { 0x09BE, 0x09BE }, { 0x09C1, 0x09C4 }, { 0x09CD, 0x09CD }, { 0x09D7, 0x09D7 }, { 0x09E2, 0x09E3 },
            { 0x0A01, 0x0A02 }, { 0x0A3C, 0x0A3C }, { 0x0A41, 0x0A42 }, { 0x0A47, 0x0A48 }, { 0x0A4B, 0x0A4D },
            { 0x0A70, 0x0A71 }, { 0x0A75, 0x0A75 }, { 0x0A81, 0x0A82 }, { 0x0ABC, 0x0ABC }, { 0x0AC1, 0x0AC5 },
            { 0x0AC7, 0x0AC8 }, { 0x0ACD, 0x0ACD }, { 0x0AE2, 0x0AE3 }, { 0x0B01, 0x0B01 }, { 0x0B3C, 0x0B3C },
            { 0x0B3E, 0x0B3F }, { 0x0B41, 0x0B44 }, { 0x0B4D, 0x0B4D }, { 0x0B55, 0x0B57 }, { 0x0B82, 0x0B82 },
            { 0x0BBE, 0x0BBE }, { 0x0BC0, 0x0BC0 }, { 0x0BCD, 0x0BCD }, { 0x0BD7, 0x0BD7 }, { 0x0C00, 0x0C00 },
            { 0x0C04, 0x0C04 }, { 0x0C3C, 0x0C3C }, { 0x0C3E, 0x0C40 }, { 0x0C46, 0x0C48 }, { 0x0C4A, 0x0C4D },
            { 0x0C55, 0x0C56 }, { 0x0C62, 0x0C63 }, { 0x0C81, 0x0C81 }, { 0x0CBC, 0x0CBC }, { 0x0CBF, 0x0CBF },
            { 0x0CC2, 0x0CC2 }, { 0x0CC6, 0x0CC6 }, { 0x0CCC, 0x0CCD }, { 0x0CD5, 0x0CD6 }, { 0x0CE2, 0x0CE3 },
            { 0x0D00, 0x0D01 }, { 0x0D3B, 0x0D3C }, { 0x0D3E, 0x0D3E }, { 0x0D41, 0x0D44 }, { 0x0D4D, 0x0D4D },
            { 0x0D57, 0x0D57 }, { 0x0D62, 0x0D63 }, { 0x0D81, 0x0D81 }, { 0x0DCA, 0x0DCA }, { 0x0DCF, 0x0DCF },
            { 0x0DD2, 0x0DD4 }, { 0x0DD6, 0x0DD6 }, { 0x0DDF, 0x0DDF }, { 0x0E31, 0x0E31 }, { 0x0E34, 0x0E3A },
            { 0x0E47, 0x0E4E }, { 0x0EB1, 0x0EB1 }, { 0x0EB4, 0x0EBC }, { 0x0EC8, 0x0ECE }, { 0x0F18, 0x0F19 },
            { 0x0F35, 0x0F35 }, { 0x0F37, 0x0F37 }, { 0x0F39, 0x0F39 }, { 0x0F71, 0x0F7E }, { 0x0F80, 0x0F84 },
            { 0x0F86, 0x0F87 }, { 0x0F8D, 0x0FBC }, { 0x0FC6, 0x0FC6 }, { 0x102D, 0x1030 }, { 0x1032, 0x1037 },
            { 0x1039, 0x103A }, { 0x103D, 0x103E }, { 0x1058, 0x1059 }, { 0x105E, 0x1060 }, { 0x1071, 0x1074 },
            { 0x1082, 0x1082 }, { 0x1085, 0x1086 }, { 0x108D, 0x108D }, { 0x109D, 0x109D }, { 0x135D, 0x135F },
            { 0x1712, 0x1714 }, { 0x1732, 0x1733 }, { 0x1752, 0x1753 }, { 0x1772, 0x1773 }, { 0x17B4, 0x17B5 },
            { 0x17B7, 0x17BD }, { 0x17C6, 0x17C6 }, { 0x17C9, 0x17D3 }, { 0x17DD, 0x17DD }, { 0x180B, 0x180D },
            { 0x180F, 0x180F }, { 0x1885, 0x1886 }, { 0x18A9, 0x18A9 }, { 0x1920, 0x1922 }, { 0x1927, 0x1928 },
            { 0x1932, 0x1932 }, { 0x1939, 0x193B }, { 0x1A17, 0x1A18 }, { 0x1A1B, 0x1A1B }, { 0x1A56, 0x1A56 },
            { 0x1A58, 0x1A5E }, { 0x1A60, 0x1A60 }, { 0x1A62, 0x1A62 }, { 0x1A65, 0x1A6C }, { 0x1A73, 0x1A7C },
            { 0x1A7F, 0x1A7F }, { 0x1AB0, 0x1ACE }, { 0x1B00, 0x1B03 }, { 0x1B34, 0x1B3A }, { 0x1B3C, 0x1B3C },
            { 0x1B42, 0x1B42 }, { 0x1B6B, 0x1B73 }, { 0x1B80, 0x1B81 }, { 0x1BA2, 0x1BA5 }, { 0x1BA8, 0x1BA9 },
            { 0x1BAB, 0x1BAD }, { 0x1BE6, 0x1BE6 }, { 0x1BE8, 0x1BE9 }, { 0x1BED, 0x1BED }, { 0x1BEF, 0x1BF1 },
            { 0x1C2C, 0x1C33 }, { 0x1C36, 0x1C37 }, { 0x1CD0, 0x1CD2 }, { 0x1CD4, 0x1CE0 }, { 0x1CE2, 0x1CE8 },
            { 0x1CED, 0x1CED }, { 0x1CF4, 0x1CF4 }, { 0x1CF8, 0x1CF9 }, { 0x1DC0, 0x1DFF }, { 0x200C, 0x200C },
            { 0x20D0, 0x20F0 }, { 0x2CEF, 0x2CF1 }, { 0x2D7F, 0x2D7F }, { 0x2DE0, 0x2DFF }, { 0x302A, 0x302F },
            { 0x3099, 0x309A }, { 0xA66F, 0xA672 }, { 0xA674, 0xA67D }, { 0xA69E, 0xA69F }, { 0xA6F0, 0xA6F1 },
            { 0xA802, 0xA802 }, { 0xA806, 0xA806 }, { 0xA80B, 0xA80B }, { 0xA825, 0xA826 }, { 0xA82C, 0xA82C },
            { 0xA8C4, 0xA8C5 }, { 0xA8E0, 0xA8F1 }, { 0xA8FF, 0xA8FF }, { 0xA926, 0xA92D }, { 0xA947, 0xA951 },
            { 0xA980, 0xA982 }, { 0xA9B3, 0xA9B3 }, { 0xA9B6, 0xA9B9 }, { 0xA9BC, 0xA9BD }, { 0xA9E5, 0xA9E5 },
            { 0xAA29, 0xAA2E }, { 0xAA31, 0xAA32 }, { 0xAA35, 0xAA36 }, { 0xAA43, 0xAA43 }, { 0xAA4C, 0xAA4C },
            { 0xAA7C, 0xAA7C }, { 0xAAB0, 0xAAB0 }, { 0xAAB2, 0xAAB4 }, { 0xAAB7, 0xAAB8 }, { 0xAABE, 0xAABF },
            { 0xAAC1, 0xAAC1 }, { 0xAAEC, 0xAAED }, { 0xAAF6, 0xAAF6 }, { 0xABE5, 0xABE5 }, { 0xABE8, 0xABE8 },
            { 0xABED, 0xABED }, { 0xFB1E, 0xFB1E }, { 0xFE00, 0xFE0F }, { 0xFE20, 0xFE2F }, { 0xFF9E, 0xFF9F },
            { 0x101FD, 0x101FD }, { 0x102E0, 0x102E0 }, { 0x10376, 0x1037A }, { 0x10A01, 0x10A03 }, { 0x10A05, 0x10A06 },
            { 0x10A0C, 0x10A0F }, { 0x10A38, 0x10A3A }, { 0x10A3F, 0x10A3F }, { 0x1D165, 0x1D165 }, { 0x1D167, 0x1D169 },
            { 0x1D16E, 0x1D172 }, { 0x1D17B, 0x1D182 }, { 0x1D185, 0x1D18B }, { 0x1D1AA, 0x1D1AD }, { 0x1D242, 0x1D244 },
            { 0x1E000, 0x1E02A }, { 0x1E8D0, 0x1E8D6 }, { 0x1E944, 0x1E94A }, { 0x1F3FB, 0x1F3FF }, { 0xE0020, 0xE007F },
            { 0xE0100, 0xE01EF },
        };

        ARC_CONSTANT("Unicode data: UAX #29 SpacingMark subset (Indic, Southeast Asian, Javanese blocks; Unicode 15.1) -- a published standard, not a tunable")
        constexpr CodePointRange kSpacingMark[] = {
            { 0x0903, 0x0903 }, { 0x093B, 0x093B }, { 0x093E, 0x0940 }, { 0x0949, 0x094C }, { 0x094E, 0x094F },
            { 0x0982, 0x0983 }, { 0x09BF, 0x09C0 }, { 0x09C7, 0x09C8 }, { 0x09CB, 0x09CC }, { 0x0A03, 0x0A03 },
            { 0x0A3E, 0x0A40 }, { 0x0A83, 0x0A83 }, { 0x0ABE, 0x0AC0 }, { 0x0AC9, 0x0AC9 }, { 0x0ACB, 0x0ACC },
            { 0x0B02, 0x0B03 }, { 0x0B40, 0x0B40 }, { 0x0B47, 0x0B48 }, { 0x0B4B, 0x0B4C }, { 0x0BBF, 0x0BBF },
            { 0x0BC1, 0x0BC2 }, { 0x0BC6, 0x0BC8 }, { 0x0BCA, 0x0BCC }, { 0x0C01, 0x0C03 }, { 0x0C41, 0x0C44 },
            { 0x0C82, 0x0C83 }, { 0x0CBE, 0x0CBE }, { 0x0CC0, 0x0CC1 }, { 0x0CC3, 0x0CC4 }, { 0x0CC7, 0x0CC8 },
            { 0x0CCA, 0x0CCB }, { 0x0D02, 0x0D03 }, { 0x0D3F, 0x0D40 }, { 0x0D46, 0x0D48 }, { 0x0D4A, 0x0D4C },
            { 0x0D82, 0x0D83 }, { 0x0DD0, 0x0DD1 }, { 0x0DD8, 0x0DDE }, { 0x0DF2, 0x0DF3 }, { 0x0E33, 0x0E33 },
            { 0x0EB3, 0x0EB3 }, { 0x0F3E, 0x0F3F }, { 0x0F7F, 0x0F7F }, { 0x1031, 0x1031 }, { 0x103B, 0x103C },
            { 0x1056, 0x1057 }, { 0x1084, 0x1084 }, { 0x17B6, 0x17B6 }, { 0x17BE, 0x17C5 }, { 0x17C7, 0x17C8 },
            { 0x1923, 0x1926 }, { 0x1929, 0x192B }, { 0x1930, 0x1931 }, { 0x1933, 0x1938 }, { 0x1A19, 0x1A1A },
            { 0x1A55, 0x1A55 }, { 0x1A57, 0x1A57 }, { 0x1A6D, 0x1A72 }, { 0x1B04, 0x1B04 }, { 0x1B3B, 0x1B3B },
            { 0x1B3D, 0x1B41 }, { 0x1B43, 0x1B44 }, { 0x1B82, 0x1B82 }, { 0x1BA1, 0x1BA1 }, { 0x1BA6, 0x1BA7 },
            { 0x1BAA, 0x1BAA }, { 0x1BE7, 0x1BE7 }, { 0x1BEA, 0x1BEC }, { 0x1BEE, 0x1BEE }, { 0x1BF2, 0x1BF3 },
            { 0x1C24, 0x1C2B }, { 0x1C34, 0x1C35 }, { 0x1CE1, 0x1CE1 }, { 0x1CF7, 0x1CF7 }, { 0xA823, 0xA824 },
            { 0xA827, 0xA827 }, { 0xA880, 0xA881 }, { 0xA8B4, 0xA8C3 }, { 0xA952, 0xA953 }, { 0xA983, 0xA983 },
            { 0xA9B4, 0xA9B5 }, { 0xA9BA, 0xA9BB }, { 0xA9BE, 0xA9C0 }, { 0xAA2F, 0xAA30 }, { 0xAA33, 0xAA34 },
            { 0xAA4D, 0xAA4D }, { 0xAAEB, 0xAAEB }, { 0xAAEE, 0xAAEF }, { 0xAAF5, 0xAAF5 }, { 0xABE3, 0xABE4 },
            { 0xABE6, 0xABE7 }, { 0xABE9, 0xABEA }, { 0xABEC, 0xABEC },
        };

        ARC_CONSTANT("Unicode data: Extended_Pictographic (emoji-data, Unicode 15.1) -- a published standard, not a tunable")
        constexpr CodePointRange kExtPict[] = {
            { 0x00A9, 0x00A9 }, { 0x00AE, 0x00AE }, { 0x203C, 0x203C }, { 0x2049, 0x2049 }, { 0x2122, 0x2122 },
            { 0x2139, 0x2139 }, { 0x2194, 0x2199 }, { 0x21A9, 0x21AA }, { 0x231A, 0x231B }, { 0x2328, 0x2328 },
            { 0x2388, 0x2388 }, { 0x23CF, 0x23CF }, { 0x23E9, 0x23F3 }, { 0x23F8, 0x23FA }, { 0x24C2, 0x24C2 },
            { 0x25AA, 0x25AB }, { 0x25B6, 0x25B6 }, { 0x25C0, 0x25C0 }, { 0x25FB, 0x25FE }, { 0x2600, 0x2605 },
            { 0x2607, 0x2612 }, { 0x2614, 0x2685 }, { 0x2690, 0x2705 }, { 0x2708, 0x2712 }, { 0x2714, 0x2714 },
            { 0x2716, 0x2716 }, { 0x271D, 0x271D }, { 0x2721, 0x2721 }, { 0x2728, 0x2728 }, { 0x2733, 0x2734 },
            { 0x2744, 0x2744 }, { 0x2747, 0x2747 }, { 0x274C, 0x274C }, { 0x274E, 0x274E }, { 0x2753, 0x2755 },
            { 0x2757, 0x2757 }, { 0x2763, 0x2767 }, { 0x2795, 0x2797 }, { 0x27A1, 0x27A1 }, { 0x27B0, 0x27B0 },
            { 0x27BF, 0x27BF }, { 0x2934, 0x2935 }, { 0x2B05, 0x2B07 }, { 0x2B1B, 0x2B1C }, { 0x2B50, 0x2B50 },
            { 0x2B55, 0x2B55 }, { 0x3030, 0x3030 }, { 0x303D, 0x303D }, { 0x3297, 0x3297 }, { 0x3299, 0x3299 },
            { 0x1F000, 0x1F0FF }, { 0x1F10D, 0x1F10F }, { 0x1F12F, 0x1F12F }, { 0x1F16C, 0x1F171 }, { 0x1F17E, 0x1F17F },
            { 0x1F18E, 0x1F18E }, { 0x1F191, 0x1F19A }, { 0x1F1AD, 0x1F1E5 }, { 0x1F201, 0x1F20F }, { 0x1F21A, 0x1F21A },
            { 0x1F22F, 0x1F22F }, { 0x1F232, 0x1F23A }, { 0x1F23C, 0x1F23F }, { 0x1F249, 0x1F3FA }, { 0x1F400, 0x1F53D },
            { 0x1F546, 0x1F64F }, { 0x1F680, 0x1F6FF }, { 0x1F774, 0x1F77F }, { 0x1F7D5, 0x1F7FF }, { 0x1F80C, 0x1F80F },
            { 0x1F848, 0x1F84F }, { 0x1F85A, 0x1F85F }, { 0x1F888, 0x1F88F }, { 0x1F8AE, 0x1F8FF }, { 0x1F90C, 0x1F93A },
            { 0x1F93C, 0x1F945 }, { 0x1F947, 0x1FAFF }, { 0x1FC00, 0x1FFFD },
        };

        ARC_CONSTANT("speed hint for the rope-level scans: the window doubles until the answer is determined, so it bounds nothing")
        constexpr ByteOffset kScanWindowBytes = 64;

        bool InTable(std::span<const CodePointRange> table, char32_t cp) noexcept
        {
            const auto it = std::upper_bound(table.begin(), table.end(), cp,
                                             [](char32_t v, const CodePointRange& r) { return v < r.lo; });
            return it != table.begin() && cp <= std::prev(it)->hi;
        }

        // A cluster always begins at q: break before it under every covered rule.
        bool IsSafeStart(std::string_view s, std::size_t q) noexcept
        {
            const Utf8::Unit u = Utf8::DecodeAt(s, q);
            if (!u.valid) return true;
            switch (ClassifyGrapheme(u.cp))
            {
            case GraphemeClass::Other:
            case GraphemeClass::CR:
            case GraphemeClass::Control:
                return true;
            default:
                return false;   // LF (CR LF), Extend/ZWJ/SpacingMark (GB9/9a), RI (GB12/13), ExtPict (GB11)
            }
        }

        // The previous boundary, or nullopt when the backward scan reached the
        // window start without proof that it is a boundary. minSafe keeps the
        // scan away from a window start that may cut a UTF-8 sequence.
        std::optional<std::size_t> PrevIn(std::string_view s, std::size_t i, bool startIsBoundary, std::size_t minSafe) noexcept
        {
            std::size_t q = Utf8::PrevUnitStart(s, i);
            while (q > 0 && !(q >= minSafe && IsSafeStart(s, q))) q = Utf8::PrevUnitStart(s, q);
            if (q == 0 && !startIsBoundary) return std::nullopt;
            std::size_t b = q;
            for (;;)
            {
                const std::size_t n = NextGraphemeBoundary(s, b);
                if (n >= i) return b;
                b = n;
            }
        }
    }

    GraphemeClass ClassifyGrapheme(char32_t cp) noexcept
    {
        if (cp == U'\r') return GraphemeClass::CR;
        if (cp == U'\n') return GraphemeClass::LF;
        if (cp == 0x200D) return GraphemeClass::ZWJ;
        if (cp >= 0x1F1E6 && cp <= 0x1F1FF) return GraphemeClass::RegionalIndicator;
        if (InTable(kControl, cp)) return GraphemeClass::Control;
        if (InTable(kExtend, cp)) return GraphemeClass::Extend;
        if (InTable(kSpacingMark, cp)) return GraphemeClass::SpacingMark;
        if (InTable(kExtPict, cp)) return GraphemeClass::ExtendedPictographic;
        return GraphemeClass::Other;
    }

    namespace Detail
    {
        std::span<const CodePointRange> GraphemeTable(GraphemeClass c) noexcept
        {
            switch (c)
            {
            case GraphemeClass::Control: return kControl;
            case GraphemeClass::Extend: return kExtend;
            case GraphemeClass::SpacingMark: return kSpacingMark;
            case GraphemeClass::ExtendedPictographic: return kExtPict;
            default: return {};
            }
        }
    }

    std::size_t NextGraphemeBoundary(std::string_view s, std::size_t i) noexcept
    {
        if (i >= s.size()) return s.size();
        const Utf8::Unit first = Utf8::DecodeAt(s, i);
        std::size_t pos = i + first.length;
        if (!first.valid) return pos;   // an invalid byte is its own cluster
        GraphemeClass prev = ClassifyGrapheme(first.cp);
        if (prev == GraphemeClass::CR) return (pos < s.size() && s[pos] == '\n') ? pos + 1 : pos;   // GB3, GB4
        if (prev == GraphemeClass::LF || prev == GraphemeClass::Control) return pos;                // GB4
        bool pict = prev == GraphemeClass::ExtendedPictographic;   // "ExtPict Extend*" so far
        bool pictZwj = false;                                       // "ExtPict Extend* ZWJ" so far
        std::size_t regional = prev == GraphemeClass::RegionalIndicator ? 1 : 0;
        while (pos < s.size())
        {
            const Utf8::Unit u = Utf8::DecodeAt(s, pos);
            if (!u.valid) break;   // break before an invalid byte
            const GraphemeClass c = ClassifyGrapheme(u.cp);
            bool join = false;
            switch (c)
            {
            case GraphemeClass::Extend:
            case GraphemeClass::ZWJ:
            case GraphemeClass::SpacingMark:
                join = true;   // GB9, GB9a
                break;
            case GraphemeClass::ExtendedPictographic:
                join = pictZwj;   // GB11
                break;
            case GraphemeClass::RegionalIndicator:
                join = prev == GraphemeClass::RegionalIndicator && regional % 2 == 1;   // GB12, GB13
                break;
            default:
                join = false;   // GB5, GB999
                break;
            }
            if (!join) break;
            pictZwj = c == GraphemeClass::ZWJ && pict;
            pict = c == GraphemeClass::ExtendedPictographic || (pict && c == GraphemeClass::Extend);
            if (c == GraphemeClass::RegionalIndicator) ++regional;
            prev = c;
            pos += u.length;
        }
        return pos;
    }

    std::size_t PrevGraphemeBoundary(std::string_view s, std::size_t i) noexcept
    {
        if (i == 0) return 0;
        return *PrevIn(s, std::min(i, s.size()), true, 0);
    }

    std::size_t CountGraphemes(std::string_view s) noexcept
    {
        std::size_t n = 0;
        for (std::size_t i = 0; i < s.size(); ++n) i = NextGraphemeBoundary(s, i);
        return n;
    }

    ByteOffset NextGraphemeBoundary(const Rope& text, ByteOffset at)
    {
        const ByteOffset size = text.Size();
        if (at >= size) return size;
        std::string window;
        for (ByteOffset w = kScanWindowBytes;; w *= 2)
        {
            const ByteOffset end = std::min(size, at + w);
            text.CopyTo({ at, end }, window);
            const std::size_t n = NextGraphemeBoundary(window, 0);
            if (end == size) return at + n;   // the window holds the rest of the text: final
            // Two undetermined outcomes grow the window:
            //  - the cluster runs to the window end (n == size): it may continue;
            //  - the scan stopped at a UTF-8 sequence the window end CUT. Those
            //    bytes decode as invalid only because the rest of the sequence
            //    lies past the window; the whole code point may be an Extend,
            //    ZWJ or ExtPict that joins the cluster ("a" + 300 x U+0301 cut
            //    at byte 64 would stop at 63). IsIncompletePrefix is true only
            //    for 1..3 trailing bytes that more bytes could complete, so a
            //    genuinely invalid byte is still final once the window grows.
            const bool cut = n < window.size() && Utf8::IsIncompletePrefix(std::string_view(window).substr(n));
            if (n < window.size() && !cut) return at + n;
        }
    }

    ByteOffset PrevGraphemeBoundary(const Rope& text, ByteOffset at)
    {
        at = std::min(at, text.Size());
        if (at == 0) return 0;
        std::string window;
        for (ByteOffset w = kScanWindowBytes;; w *= 2)
        {
            const ByteOffset start = at > w ? at - w : 0;
            text.CopyTo({ start, at }, window);
            // A window that does not start the text may start inside a UTF-8
            // sequence: units within its first 4 bytes are not trusted.
            if (const auto b = PrevIn(window, window.size(), start == 0, start == 0 ? 0 : 4)) return start + *b;
        }
    }
}
