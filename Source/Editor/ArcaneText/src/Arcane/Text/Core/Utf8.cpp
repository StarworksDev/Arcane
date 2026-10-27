#include <Arcane/Text/Core/Utf8.hpp>

namespace Arcane::Text::Utf8
{
    namespace
    {
        // A lead byte's sequence length and its second byte's legal range
        // (Unicode Table 3-7). length 0 = never a lead (80..C1, F5..FF).
        struct LeadInfo
        {
            std::uint8_t length;
            std::uint8_t lo;
            std::uint8_t hi;
        };

        constexpr LeadInfo Lead(unsigned char b) noexcept
        {
            if (b < 0x80) return { 1, 0, 0 };
            if (b >= 0xC2 && b <= 0xDF) return { 2, 0x80, 0xBF };
            if (b == 0xE0) return { 3, 0xA0, 0xBF };
            if ((b >= 0xE1 && b <= 0xEC) || b == 0xEE || b == 0xEF) return { 3, 0x80, 0xBF };
            if (b == 0xED) return { 3, 0x80, 0x9F };
            if (b == 0xF0) return { 4, 0x90, 0xBF };
            if (b >= 0xF1 && b <= 0xF3) return { 4, 0x80, 0xBF };
            if (b == 0xF4) return { 4, 0x80, 0x8F };
            return { 0, 0, 0 };
        }

        unsigned char At(std::string_view s, std::size_t i) noexcept { return static_cast<unsigned char>(s[i]); }
    }

    Unit DecodeAt(std::string_view s, std::size_t i) noexcept
    {
        const unsigned char b0 = At(s, i);
        const LeadInfo li = Lead(b0);
        if (li.length == 1) return { b0, 1, true };
        if (li.length == 0 || i + li.length > s.size()) return { b0, 1, false };
        const unsigned char b1 = At(s, i + 1);
        if (b1 < li.lo || b1 > li.hi) return { b0, 1, false };
        if (li.length == 2) return { (char32_t(b0 & 0x1Fu) << 6) | (b1 & 0x3Fu), 2, true };
        const unsigned char b2 = At(s, i + 2);
        if (!IsContinuation(b2)) return { b0, 1, false };
        if (li.length == 3)
            return { (char32_t(b0 & 0x0Fu) << 12) | (char32_t(b1 & 0x3Fu) << 6) | (b2 & 0x3Fu), 3, true };
        const unsigned char b3 = At(s, i + 3);
        if (!IsContinuation(b3)) return { b0, 1, false };
        return { (char32_t(b0 & 0x07u) << 18) | (char32_t(b1 & 0x3Fu) << 12) | (char32_t(b2 & 0x3Fu) << 6) | (b3 & 0x3Fu),
                 4, true };
    }

    std::size_t PrevUnitStart(std::string_view s, std::size_t i) noexcept
    {
        // A valid multi-byte sequence ending exactly at i starts 2..4 bytes back
        // at a lead byte. A lead byte can never sit inside an earlier valid
        // sequence, so the forward segmentation also lands on it. Anything else
        // makes byte i-1 a one-byte unit.
        for (std::size_t len = 2; len <= 4 && len <= i; ++len)
        {
            const Unit u = DecodeAt(s, i - len);
            if (u.valid && u.length == len) return i - len;
        }
        return i - 1;
    }

    bool IsValid(std::string_view s) noexcept { return FirstInvalid(s) == std::string_view::npos; }

    std::size_t FirstInvalid(std::string_view s) noexcept
    {
        for (std::size_t i = 0; i < s.size();)
        {
            const Unit u = DecodeAt(s, i);
            if (!u.valid) return i;
            i += u.length;
        }
        return std::string_view::npos;
    }

    bool IsIncompletePrefix(std::string_view s) noexcept
    {
        if (s.empty() || s.size() > 3) return false;
        const LeadInfo li = Lead(At(s, 0));
        if (li.length <= s.size()) return false;   // not a lead, ASCII, or already long enough
        if (s.size() >= 2 && (At(s, 1) < li.lo || At(s, 1) > li.hi)) return false;
        if (s.size() >= 3 && !IsContinuation(At(s, 2))) return false;
        return true;
    }

    void Append(std::string& out, char32_t cp)
    {
        if (cp < 0x80)
        {
            out.push_back(static_cast<char>(cp));
        }
        else if (cp < 0x800)
        {
            out.push_back(static_cast<char>(0xC0u | (cp >> 6)));
            out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
        }
        else if (cp < 0x10000)
        {
            out.push_back(static_cast<char>(0xE0u | (cp >> 12)));
            out.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
            out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
        }
        else
        {
            out.push_back(static_cast<char>(0xF0u | (cp >> 18)));
            out.push_back(static_cast<char>(0x80u | ((cp >> 12) & 0x3Fu)));
            out.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
            out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
        }
    }

    std::size_t CountUnits(std::string_view s) noexcept
    {
        std::size_t n = 0;
        for (std::size_t i = 0; i < s.size(); ++n) i += DecodeAt(s, i).length;
        return n;
    }
}
