#include <Arcane/Text/Core/TextSearch.hpp>

#include <algorithm>
#include <cctype>

namespace Arcane::Text::TextSearch
{
    namespace
    {
        bool HexIsLineBreak(std::string_view digits)
        {
            if (digits.empty()) return false;
            unsigned value = 0;
            for (const char c : digits)
            {
                const int d = (c >= '0' && c <= '9') ? c - '0'
                            : (c >= 'a' && c <= 'f') ? c - 'a' + 10
                            : (c >= 'A' && c <= 'F') ? c - 'A' + 10 : -1;
                if (d < 0) return false;
                value = value * 16 + static_cast<unsigned>(d);
                if (value > 0x10FFFF) return false;
            }
            return value == 0x0A || value == 0x0D;
        }
    }

    std::string EscapeLiteral(std::string_view text)
    {
        std::string out;
        out.reserve(text.size() * 2);
        for (const char c : text)
        {
            switch (c)
            {
            case '\\': case '^': case '$': case '.': case '|': case '?': case '*': case '+':
            case '(': case ')': case '[': case ']': case '{': case '}':
                out.push_back('\\');
                break;
            default:
                break;
            }
            out.push_back(c);
        }
        return out;
    }

    bool PatternNeedsMultiline(std::string_view p)
    {
        for (std::size_t i = 0; i < p.size(); ++i)
        {
            const char c = p[i];
            if (c == '\n' || c == '\r') return true;                 // a literal line break in the pattern
            if (c == '\\' && i + 1 < p.size())
            {
                const char e = p[i + 1];
                if (e == 'n' || e == 'r' || e == 'R' || e == 'v') return true;   // \v: PCRE2 vertical space includes LF
                if (e == 'x')
                {
                    if (i + 2 < p.size() && p[i + 2] == '{')
                    {
                        const std::size_t close = p.find('}', i + 3);
                        if (close != std::string_view::npos && HexIsLineBreak(p.substr(i + 3, close - (i + 3)))) return true;
                    }
                    else
                    {
                        std::size_t n = 0;
                        while (n < 2 && i + 2 + n < p.size() && std::isxdigit(static_cast<unsigned char>(p[i + 2 + n]))) ++n;
                        if (HexIsLineBreak(p.substr(i + 2, n))) return true;
                    }
                }
                if (e == 'c' && i + 2 < p.size())
                {
                    const char k = p[i + 2];
                    if (k == 'J' || k == 'j' || k == 'M' || k == 'm') return true;
                }
                if (e == '0' && (p.substr(i + 1, 3) == "012" || p.substr(i + 1, 3) == "015")) return true;
                ++i;   // the escaped character is consumed
                continue;
            }
            if (c == '(' && i + 1 < p.size() && p[i + 1] == '?')
            {
                for (std::size_t j = i + 2; j < p.size(); ++j)
                {
                    const char f = p[j];
                    if (f == 's') return true;                       // (?s) / (?is: -- dot matches a line break
                    if (f == '-' || f == ')' || f == ':') break;     // (?-s) turns it off; the flag list ended
                    if (!std::isalpha(static_cast<unsigned char>(f)) && f != '^') break;
                }
            }
        }
        return false;
    }

    std::string WordClass(std::string_view wordChars)
    {
        const std::string_view chars = wordChars.empty() ? std::string_view("A-Za-z0-9_") : wordChars;
        return "(?:[" + std::string(chars) + "]|[\\p{L}\\p{N}])";   // each branch one character: a valid lookbehind
    }

    std::vector<ByteRange> NormalizeScope(std::vector<ByteRange> scope)
    {
        std::erase_if(scope, [](const ByteRange& r) { return r.end <= r.begin; });
        std::sort(scope.begin(), scope.end(), [](const ByteRange& a, const ByteRange& b) { return a.begin < b.begin; });
        std::vector<ByteRange> out;
        for (const ByteRange& r : scope)
        {
            if (!out.empty() && r.begin <= out.back().end) out.back().end = std::max(out.back().end, r.end);
            else out.push_back(r);
        }
        return out;
    }

    CompiledQuery Compile(const SearchQuery& q, std::string_view wordChars)
    {
        CompiledQuery out;
        out.scope = NormalizeScope(q.scope);
        if (q.text.empty()) return out;                              // empty: invalid, no error to show
        std::string body = q.regex ? q.text : EscapeLiteral(q.text);
        out.multiline = q.forceMultiline || PatternNeedsMultiline(body);
        if (q.wholeWord)
        {
            const std::string k = WordClass(wordChars);
            body = "(?<!" + k + ")(?:" + body + ")(?!" + k + ")";
        }
        RegexOptions options = RegexOptions::None;
        if (!q.caseSensitive) options = options | RegexOptions::Caseless;
        if (out.multiline) options = options | RegexOptions::Multiline;   // PCRE2_MULTILINE on the materialized copy
        auto compiled = Regex::Compile(body, options);
        out.pattern = std::move(body);
        if (compiled) out.regex = std::move(*compiled);
        else out.error = compiled.error().message.empty() ? std::string("invalid pattern") : compiled.error().message;
        return out;
    }
}
