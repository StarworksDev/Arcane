#include <Arcane/Text/Syntax/ScopeTest.hpp>

#include <Arcane/Text/Syntax/StateTable.hpp>
#include <Arcane/Text/Syntax/Tokenizer.hpp>

#include <algorithm>

namespace Arcane::Text
{
    namespace
    {
        std::vector<std::string_view> SplitLines(std::string_view text)
        {
            std::vector<std::string_view> out;
            while (!text.empty())
            {
                const std::size_t nl = text.find('\n');
                std::string_view line = text.substr(0, nl);
                if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
                out.push_back(line);
                if (nl == std::string_view::npos) break;
                text.remove_prefix(nl + 1);
            }
            return out;
        }

        bool Quoted(std::string_view& s, std::string_view key, std::string& value)
        {
            if (!s.starts_with(key)) return false;
            s.remove_prefix(key.size());
            const std::size_t q = s.find('"');
            if (q == std::string_view::npos) return false;
            value = std::string(s.substr(0, q));
            s.remove_prefix(q + 1);
            return true;
        }

        ScopeId ScopeAt(const LineTokens& t, std::uint32_t col)
        {
            const auto it = std::upper_bound(t.runs.begin(), t.runs.end(), col,
                                             [](std::uint32_t c, const TokenRun& r) { return c < r.byteStart; });
            return it == t.runs.begin() ? 0 : std::prev(it)->scope;
        }

        bool Matches(std::string_view expected, ScopeId actualId, const std::string& actual)
        {
            if (expected == "none") return actualId == 0;
            return actual == expected || (actual.size() > expected.size() && actual.starts_with(expected) && actual[expected.size()] == '.');
        }
    }

    std::string ScopeTestResult::Report() const
    {
        std::string out = "grammar \"" + grammar + "\": " + std::to_string(assertions) + " assertions";
        if (!error.empty()) out += "; error: " + error;
        for (const ScopeTestFailure& f : failures)
            out += "\n  sample line " + std::to_string(f.fileLine) + " (source line " + std::to_string(f.sourceLine) + ", col " +
                   std::to_string(f.column) + "): expected " + f.expected + ", got " + (f.actual.empty() ? "none" : f.actual) +
                   (f.note.empty() ? "" : " [" + f.note + "]");
        return out;
    }

    ScopeTestResult RunScopeTest(std::string_view fileText, const GrammarRegistry& registry, MatchScratch& scratch)
    {
        ScopeTestResult out;
        const std::vector<std::string_view> lines = SplitLines(fileText);
        std::string marker;
        {
            std::string_view head = lines.empty() ? std::string_view() : lines[0];
            if (!Quoted(head, "#! arcsyntax-test grammar=\"", out.grammar) || !Quoted(head, " marker=\"", marker) || marker.empty())
            {
                out.error = "line 1 must be: #! arcsyntax-test grammar=\"<name>\" marker=\"<marker>\"";
                return out;
            }
        }
        const GrammarSnapshot g = registry.Find(out.grammar);
        if (!g)
        {
            out.error = "grammar \"" + out.grammar + "\" is not loaded";
            return out;
        }
        StateTable states;
        Tokenizer tokenizer(*g, states, scratch);
        LineTokens tokens;
        std::string_view source;
        bool haveSource = false;
        std::uint32_t sourceLine = 0;
        StateId state = StateTable::kRoot;

        for (std::size_t i = 1; i < lines.size(); ++i)
        {
            const auto fileLine = static_cast<std::uint32_t>(i + 1);
            const std::string_view l = lines[i];
            if (!l.starts_with(marker))
            {
                source = l;
                haveSource = true;
                sourceLine = fileLine;
                tokens = tokenizer.TokenizeLine(source, state);
                state = tokens.endState;
                continue;
            }
            std::string_view rest = l.substr(marker.size());
            const std::size_t spaces = rest.find_first_not_of(' ');
            const auto malformed = [&](std::string note) {
                out.failures.push_back({ fileLine, sourceLine, 0, "<assertion>", std::string(l), std::move(note) });
            };
            if (spaces == std::string_view::npos) { malformed("malformed"); continue; }
            rest.remove_prefix(spaces);
            std::uint32_t firstCol = 0, count = 0;
            if (rest.starts_with("<-"))
            {
                count = 1;
                rest.remove_prefix(2);
            }
            else
            {
                const std::size_t carets = rest.find_first_not_of('^');
                count = static_cast<std::uint32_t>(carets == std::string_view::npos ? rest.size() : carets);
                if (count == 0) { malformed("malformed"); continue; }
                firstCol = static_cast<std::uint32_t>(marker.size() + spaces);
                rest.remove_prefix(count);
            }
            if (rest.empty() || rest.front() != ' ') { malformed("malformed: a space must separate the marks from the scope"); continue; }
            rest.remove_prefix(rest.find_first_not_of(' ') == std::string_view::npos ? rest.size() : rest.find_first_not_of(' '));
            bool negate = false;
            if (rest.starts_with("- "))
            {
                negate = true;
                rest.remove_prefix(2);
                rest.remove_prefix(std::min(rest.size(), rest.find_first_not_of(' ')));
            }
            const std::size_t scopeEnd = rest.find(' ');
            const std::string expected(rest.substr(0, scopeEnd));
            if (expected.empty() || (scopeEnd != std::string_view::npos && rest.find_first_not_of(' ', scopeEnd) != std::string_view::npos))
            {
                malformed("malformed");
                continue;
            }
            if (!haveSource)
            {
                out.failures.push_back({ fileLine, 0, firstCol, expected, {}, "assertion before any source line" });
                continue;
            }
            for (std::uint32_t c = firstCol; c < firstCol + count; ++c)
            {
                ++out.assertions;
                if (c >= source.size())
                {
                    out.failures.push_back({ fileLine, sourceLine, c, expected, {}, "column past the end of the source line" });
                    continue;
                }
                const ScopeId id = ScopeAt(tokens, c);
                const std::string actual = registry.Scopes().Name(id);
                if (Matches(expected, id, actual) == negate)
                    out.failures.push_back({ fileLine, sourceLine, c, (negate ? "- " : "") + expected, actual, {} });
            }
        }
        if (out.assertions == 0 && out.error.empty()) out.error = "the sample has no assertions";
        return out;
    }
}
