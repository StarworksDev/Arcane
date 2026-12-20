#include <Arcane/Text/Syntax/Grammar.hpp>

#include <Json.hpp>

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <initializer_list>
#include <limits>
#include <optional>

namespace Arcane::Text
{
    namespace
    {
        using Json = nlohmann::json;

        ARC_CONSTANT("sanity bound, not a tunable: region nesting deeper than this in a grammar file is a mistake, refused before it can recurse the parser")
        constexpr int kMaxRuleDepth = 32;

        std::unexpected<GrammarError> Fail(std::string path, std::string message)
        {
            return std::unexpected(GrammarError{ std::move(path), std::move(message) });
        }

        std::string Join(const std::string& path, std::string_view key)
        {
            return path.empty() ? std::string(key) : path + "." + std::string(key);
        }

        std::expected<void, GrammarError> OnlyKeys(const Json& obj, const std::string& path, std::initializer_list<std::string_view> allowed)
        {
            for (auto it = obj.begin(); it != obj.end(); ++it)
                if (std::find(allowed.begin(), allowed.end(), std::string_view(it.key())) == allowed.end())
                    return Fail(path, "unknown key \"" + it.key() + "\"");
            return {};
        }

        // The path travels in GrammarError::rulePath only; Text() prefixes it
        // once ("foldMarkers: missing \"end\"").
        std::expected<std::string, GrammarError> String(const Json& obj, std::string_view key, const std::string& path, bool required)
        {
            const auto it = obj.find(std::string(key));
            if (it == obj.end())
            {
                if (required) return Fail(path, "missing \"" + std::string(key) + "\"");
                return std::string();
            }
            if (!it->is_string() || it->get<std::string>().empty())
                return Fail(path, "\"" + std::string(key) + "\" must be a non-empty string");
            return it->get<std::string>();
        }

        std::expected<std::string, GrammarError> Scope(const Json& obj, std::string_view key, const std::string& path)
        {
            auto s = String(obj, key, path, false);
            if (!s) return s;
            if (!s->empty() && !IsValidScopeName(*s)) return Fail(path, "\"" + std::string(key) + "\" \"" + *s + "\" is not a scope name");
            return s;
        }

        // A JSON integer as int64, or nullopt (not an integer, or above
        // INT64_MAX). Callers range-check before narrowing, so 4294967297
        // never reads as 1.
        std::optional<std::int64_t> Int64(const Json& j)
        {
            if (j.is_number_unsigned())
            {
                const std::uint64_t u = j.get<std::uint64_t>();
                if (u > static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max())) return std::nullopt;
                return static_cast<std::int64_t>(u);
            }
            if (j.is_number_integer()) return j.get<std::int64_t>();
            return std::nullopt;
        }

        std::expected<std::vector<std::pair<std::string, std::string>>, GrammarError>
        Pairs(const Json& obj, std::string_view key, bool singleChars)
        {
            std::vector<std::pair<std::string, std::string>> out;
            const auto it = obj.find(std::string(key));
            if (it == obj.end()) return out;
            const std::string what = "\"" + std::string(key) + "\" must be an array of [open, close] " +
                                     (singleChars ? "single ASCII characters" : "non-empty strings");
            if (!it->is_array()) return Fail(std::string(key), what);
            for (const Json& p : *it)
            {
                if (!p.is_array() || p.size() != 2 || !p[0].is_string() || !p[1].is_string()) return Fail(std::string(key), what);
                std::string a = p[0].get<std::string>(), b = p[1].get<std::string>();
                const auto ok = [singleChars](const std::string& s) {
                    return singleChars ? (s.size() == 1 && static_cast<unsigned char>(s[0]) > 0x20 && static_cast<unsigned char>(s[0]) < 0x7f)
                                       : !s.empty();
                };
                if (!ok(a) || !ok(b)) return Fail(std::string(key), what);
                out.emplace_back(std::move(a), std::move(b));
            }
            return out;
        }

        std::expected<RuleDesc, GrammarError> ParseRule(const Json& j, const std::string& path, int depth)
        {
            if (depth > kMaxRuleDepth) return Fail(path, "rules nested deeper than " + std::to_string(kMaxRuleDepth) + " levels");
            if (!j.is_object()) return Fail(path, "a rule must be an object");
            const bool hasMatch = j.contains("match"), hasBegin = j.contains("begin");
            if (hasMatch == hasBegin) return Fail(path, hasMatch ? "has both \"match\" and \"begin\"" : "needs \"match\" or \"begin\"");
            RuleDesc r;
            r.path = path;
            if (hasMatch)
            {
                r.kind = RuleDesc::Kind::Match;
                if (auto k = OnlyKeys(j, path, { "match", "scope", "captures", "keywords" }); !k) return std::unexpected(k.error());
                auto m = String(j, "match", path, true);  if (!m) return std::unexpected(m.error());
                auto s = Scope(j, "scope", path);         if (!s) return std::unexpected(s.error());
                r.match = std::move(*m);
                r.scope = std::move(*s);
                if (const auto c = j.find("captures"); c != j.end())
                {
                    const std::string cp = Join(path, "captures");
                    if (!c->is_object()) return Fail(cp, "must be an object of \"group\": scope");
                    for (auto it = c->begin(); it != c->end(); ++it)
                    {
                        const std::string& g = it.key();
                        if (g.empty() || g.size() > 3 || !std::all_of(g.begin(), g.end(), [](char ch) { return ch >= '0' && ch <= '9'; }))
                            return Fail(cp, "\"" + g + "\" is not a group number");
                        if (!it->is_string() || !IsValidScopeName(it->get<std::string>()))
                            return Fail(cp, "\"" + g + "\" must map to a scope name");
                        r.captures.emplace_back(static_cast<std::uint32_t>(std::stoul(g)), it->get<std::string>());
                    }
                    std::sort(r.captures.begin(), r.captures.end());
                }
                if (const auto k = j.find("keywords"); k != j.end())
                {
                    const std::string kp = Join(path, "keywords");
                    if (!k->is_object()) return Fail(kp, "must be an object of scope: [words]");
                    for (auto it = k->begin(); it != k->end(); ++it)
                    {
                        if (!IsValidScopeName(it.key())) return Fail(kp, "\"" + it.key() + "\" is not a scope name");
                        if (!it->is_array()) return Fail(kp, "\"" + it.key() + "\" must be an array of words");
                        std::vector<std::string> words;
                        for (const Json& w : *it)
                        {
                            if (!w.is_string() || w.get<std::string>().empty()) return Fail(kp, "\"" + it.key() + "\" holds an empty or non-string word");
                            words.push_back(w.get<std::string>());
                        }
                        r.keywords.emplace_back(it.key(), std::move(words));
                    }
                }
                return r;
            }
            r.kind = RuleDesc::Kind::Region;
            if (auto k = OnlyKeys(j, path, { "begin", "end", "escape", "scope", "contentScope", "patterns", "embed" }); !k)
                return std::unexpected(k.error());
            auto b = String(j, "begin", path, true);         if (!b) return std::unexpected(b.error());
            auto e = String(j, "end", path, true);           if (!e) return std::unexpected(e.error());
            auto x = String(j, "escape", path, false);       if (!x) return std::unexpected(x.error());
            auto s = Scope(j, "scope", path);                if (!s) return std::unexpected(s.error());
            auto c = Scope(j, "contentScope", path);         if (!c) return std::unexpected(c.error());
            auto em = String(j, "embed", path, false);       if (!em) return std::unexpected(em.error());
            r.begin = std::move(*b);
            r.end = std::move(*e);
            r.escape = std::move(*x);
            r.scope = std::move(*s);
            r.contentScope = std::move(*c);
            r.embed = std::move(*em);
            if (const auto p = j.find("patterns"); p != j.end())
            {
                if (!r.embed.empty()) return Fail(path, "\"embed\" and \"patterns\" cannot be combined (the embedded grammar supplies the rules)");
                if (!p->is_array()) return Fail(path, "\"patterns\" must be an array");
                for (std::size_t i = 0; i < p->size(); ++i)
                {
                    auto child = ParseRule((*p)[i], path + ".patterns[" + std::to_string(i) + "]", depth + 1);
                    if (!child) return std::unexpected(child.error());
                    r.patterns.push_back(std::move(*child));
                }
            }
            return r;
        }
    }

    bool IsValidScopeName(std::string_view scope) noexcept
    {
        if (scope.empty() || scope.front() == '.' || scope.back() == '.') return false;
        char prev = '\0';
        for (const char c : scope)
        {
            const bool word = std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '-' || c == '+';
            if (!word && c != '.') return false;
            if (c == '.' && prev == '.') return false;
            prev = c;
        }
        return true;
    }

    std::expected<GrammarDesc, GrammarError> ParseGrammar(std::string_view jsonText)
    {
        // R3-14 (errors are values): the non-throwing parse; a syntax error reports "not valid JSON" without the byte
        // position (a positioned message is a nice-to-have, not v1). Every field below is read type-checked.
        const Json doc = Json::parse(jsonText.begin(), jsonText.end(), nullptr, /*allow_exceptions*/ false);
        if (doc.is_discarded()) return Fail("", "not valid JSON");
        if (!doc.is_object()) return Fail("", "the file must hold a JSON object");
        if (auto k = OnlyKeys(doc, "", { "format", "version", "name", "scope", "notice", "files", "firstLine", "comment", "brackets",
                                         "autoClose", "indent", "wordChars", "symbols", "foldMarkers", "lineLocal", "patterns" }); !k)
            return std::unexpected(k.error());
        if (const auto f = doc.find("format"); f == doc.end() || !f->is_string() || f->get<std::string>() != "arcsyntax")
            return Fail("", "\"format\" must be \"arcsyntax\"");
        if (const auto v = doc.find("version"); v == doc.end() || Int64(*v) != std::optional<std::int64_t>(kArcSyntaxVersion))
            return Fail("", "unsupported \"version\" (this editor reads " + std::to_string(kArcSyntaxVersion) + ")");

        GrammarDesc g;
        auto name = String(doc, "name", "", true);           if (!name) return std::unexpected(name.error());
        auto scope = String(doc, "scope", "", true);         if (!scope) return std::unexpected(scope.error());
        if (!IsValidScopeName(*scope)) return Fail("", "\"scope\" \"" + *scope + "\" is not a scope name");
        auto notice = String(doc, "notice", "", false);      if (!notice) return std::unexpected(notice.error());
        auto firstLine = String(doc, "firstLine", "", false); if (!firstLine) return std::unexpected(firstLine.error());
        g.name = std::move(*name);
        g.scope = std::move(*scope);
        g.notice = std::move(*notice);
        g.firstLine = std::move(*firstLine);

        if (const auto f = doc.find("files"); f != doc.end())
        {
            if (!f->is_array()) return Fail("", "\"files\" must be an array of strings");
            for (const Json& e : *f)
            {
                if (!e.is_string() || e.get<std::string>().empty()) return Fail("", "\"files\" must be an array of non-empty strings");
                std::string s = e.get<std::string>();
                std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
                g.files.push_back(std::move(s));
            }
        }
        if (const auto c = doc.find("comment"); c != doc.end())
        {
            if (!c->is_object()) return Fail("", "\"comment\" must be an object");
            if (auto k = OnlyKeys(*c, "comment", { "line", "block" }); !k) return std::unexpected(k.error());
            auto line = String(*c, "line", "comment", false); if (!line) return std::unexpected(line.error());
            g.lineComment = std::move(*line);
            if (const auto b = c->find("block"); b != c->end())
            {
                if (!b->is_array() || b->size() != 2 || !(*b)[0].is_string() || !(*b)[1].is_string() ||
                    (*b)[0].get<std::string>().empty() || (*b)[1].get<std::string>().empty())
                    return Fail("comment", "\"block\" must be [open, close]");
                g.blockCommentBegin = (*b)[0].get<std::string>();
                g.blockCommentEnd = (*b)[1].get<std::string>();
            }
        }
        auto brackets = Pairs(doc, "brackets", true);   if (!brackets) return std::unexpected(brackets.error());
        for (const auto& [o, c] : *brackets) g.brackets.emplace_back(o[0], c[0]);
        auto autoClose = Pairs(doc, "autoClose", false); if (!autoClose) return std::unexpected(autoClose.error());
        g.autoClose = std::move(*autoClose);
        if (const auto in = doc.find("indent"); in != doc.end())
        {
            if (!in->is_object()) return Fail("", "\"indent\" must be an object");
            if (auto k = OnlyKeys(*in, "indent", { "increase", "decrease" }); !k) return std::unexpected(k.error());
            auto inc = String(*in, "increase", "indent", false); if (!inc) return std::unexpected(inc.error());
            auto dec = String(*in, "decrease", "indent", false); if (!dec) return std::unexpected(dec.error());
            g.indentIncrease = std::move(*inc);
            g.indentDecrease = std::move(*dec);
        }
        if (doc.contains("wordChars"))
        {
            auto w = String(doc, "wordChars", "", true); if (!w) return std::unexpected(w.error());
            g.wordChars = std::move(*w);
        }
        if (const auto s = doc.find("symbols"); s != doc.end())
        {
            if (!s->is_array()) return Fail("symbols", "\"symbols\" must be an array");
            for (std::size_t i = 0; i < s->size(); ++i)
            {
                const Json& e = (*s)[i];
                const std::string sp = "symbols[" + std::to_string(i) + "]";
                if (!e.is_object()) return Fail(sp, "a symbols entry must be an object");
                if (auto k = OnlyKeys(e, sp, { "match", "name", "kind" }); !k) return std::unexpected(k.error());
                auto m = String(e, "match", sp, true); if (!m) return std::unexpected(m.error());
                auto kind = String(e, "kind", sp, true); if (!kind) return std::unexpected(kind.error());
                const auto n = e.find("name");
                const std::optional<std::int64_t> group = n == e.end() ? std::nullopt : Int64(*n);
                if (!group || *group < 0 || *group > static_cast<std::int64_t>(std::numeric_limits<std::uint32_t>::max()))
                    return Fail(sp, "symbols \"name\" must be a capture group number from 0 to " +
                                    std::to_string(std::numeric_limits<std::uint32_t>::max()));
                g.symbols.push_back({ std::move(*m), static_cast<std::uint32_t>(*group), std::move(*kind) });
            }
        }
        if (const auto fm = doc.find("foldMarkers"); fm != doc.end())
        {
            if (!fm->is_object()) return Fail("foldMarkers", "\"foldMarkers\" must be an object");
            if (auto k = OnlyKeys(*fm, "foldMarkers", { "begin", "end" }); !k) return std::unexpected(k.error());
            auto b = String(*fm, "begin", "foldMarkers", true); if (!b) return std::unexpected(b.error());
            auto e = String(*fm, "end", "foldMarkers", true);   if (!e) return std::unexpected(e.error());
            g.foldBegin = std::move(*b);
            g.foldEnd = std::move(*e);
        }
        if (const auto ll = doc.find("lineLocal"); ll != doc.end())
        {
            if (!ll->is_boolean()) return Fail("", "\"lineLocal\" must be true or false");
            g.lineLocal = ll->get<bool>();
        }
        const auto p = doc.find("patterns");
        if (p == doc.end() || !p->is_array()) return Fail("", "missing \"patterns\" array");
        for (std::size_t i = 0; i < p->size(); ++i)
        {
            auto rule = ParseRule((*p)[i], "patterns[" + std::to_string(i) + "]", 1);
            if (!rule) return std::unexpected(rule.error());
            g.patterns.push_back(std::move(*rule));
        }
        return g;
    }

    namespace
    {
        struct Compiler
        {
            ScopeTable& scopes;
            GrammarRulesData& out;
            // One compile per distinct pattern text. .arcsyntax has no include, so nested regions repeat their
            // rules at every level (Python's brackets: ~1600 patterns, ~40 distinct); a compiled Regex is
            // immutable and shared read-only (spec s4.2), and the tokenizer keys its per-rule state by rule
            // index, never by Regex, so rules may share one.
            std::unordered_map<std::string, std::shared_ptr<const Regex>, TransparentStringHash, std::equal_to<>> compiled;

            std::expected<std::shared_ptr<const Regex>, GrammarError> Re(const std::string& pattern, const std::string& path)
            {
                if (const auto it = compiled.find(pattern); it != compiled.end()) return it->second;
                auto re = Regex::Compile(pattern, RegexOptions::Ucp);
                if (!re) return Fail(path, re.error().message + " (at offset " + std::to_string(re.error().offset) + ")");
                compiled.emplace(pattern, *re);
                return *re;
            }

            ScopeRef Ref(const std::string& name)
            {
                if (name.empty()) return {};
                return ScopeRef{ scopes.Intern(name), RunFlagsForScopeName(name) };
            }

            std::int32_t EmbedIndex(const std::string& name)
            {
                for (std::size_t i = 0; i < out.embedNames.size(); ++i)
                    if (out.embedNames[i] == name) return static_cast<std::int32_t>(i);
                out.embedNames.push_back(name);
                return static_cast<std::int32_t>(out.embedNames.size() - 1);
            }

            // Returns the new rule's index. Children are compiled after the
            // parent slot exists, so indices stay stable (`rules` may grow).
            std::expected<std::uint32_t, GrammarError> Rule(const RuleDesc& d)
            {
                const std::uint32_t index = static_cast<std::uint32_t>(out.rules.size());
                out.rules.emplace_back();
                CompiledRule r;
                r.kind = d.kind;
                r.path = d.path;
                r.scope = Ref(d.scope);
                if (d.kind == RuleDesc::Kind::Match)
                {
                    auto m = Re(d.match, d.path + ".match"); if (!m) return std::unexpected(m.error());
                    r.match = *m;
                    for (const auto& [group, scope] : d.captures)
                    {
                        if (group > r.match->CaptureCount())
                            return Fail(d.path + ".captures", "group " + std::to_string(group) + " but the pattern has " +
                                                              std::to_string(r.match->CaptureCount()) + " groups");
                        r.captures.emplace_back(group, Ref(scope));
                    }
                    for (const auto& [scope, words] : d.keywords)
                        for (const std::string& w : words) r.keywords.insert_or_assign(w, Ref(scope));
                }
                else
                {
                    auto b = Re(d.begin, d.path + ".begin"); if (!b) return std::unexpected(b.error());
                    auto e = Re(d.end, d.path + ".end");     if (!e) return std::unexpected(e.error());
                    r.match = *b;
                    r.end = *e;
                    if (!d.escape.empty())
                    {
                        auto x = Re(d.escape, d.path + ".escape"); if (!x) return std::unexpected(x.error());
                        r.escape = *x;
                    }
                    r.contentScope = Ref(d.contentScope);
                    r.contentFlags = r.contentScope.id ? r.contentScope.flags : r.scope.flags;
                    if (!d.embed.empty()) r.embed = EmbedIndex(d.embed);
                    for (const RuleDesc& c : d.patterns)
                    {
                        auto child = Rule(c); if (!child) return std::unexpected(child.error());
                        r.children.push_back(*child);
                    }
                }
                out.rules[index] = std::move(r);
                return index;
            }

            std::expected<std::shared_ptr<const Regex>, GrammarError> Optional(const std::string& pattern, const std::string& path)
            {
                if (pattern.empty()) return std::shared_ptr<const Regex>();
                return Re(pattern, path);
            }
        };
    }

    std::expected<std::shared_ptr<const GrammarRules>, GrammarError> CompileGrammarRules(GrammarDesc desc, ScopeTable& scopes)
    {
        GrammarRulesData data;
        Compiler c{ scopes, data };
        data.rootScope = scopes.Intern(desc.scope);
        for (const RuleDesc& d : desc.patterns)
        {
            auto index = c.Rule(d); if (!index) return std::unexpected(index.error());
            data.root.push_back(*index);
        }
        auto first = c.Optional(desc.firstLine, "firstLine");        if (!first) return std::unexpected(first.error());
        auto fb = c.Optional(desc.foldBegin, "foldMarkers.begin");   if (!fb) return std::unexpected(fb.error());
        auto fe = c.Optional(desc.foldEnd, "foldMarkers.end");       if (!fe) return std::unexpected(fe.error());
        auto ii = c.Optional(desc.indentIncrease, "indent.increase"); if (!ii) return std::unexpected(ii.error());
        auto id = c.Optional(desc.indentDecrease, "indent.decrease"); if (!id) return std::unexpected(id.error());
        auto wc = c.Re("[" + desc.wordChars + "]", "wordChars");     if (!wc) return std::unexpected(wc.error());
        data.firstLine = *first;
        data.foldBegin = *fb;
        data.foldEnd = *fe;
        data.indentIncrease = *ii;
        data.indentDecrease = *id;
        data.wordClass = *wc;
        for (std::size_t i = 0; i < desc.symbols.size(); ++i)
        {
            const SymbolDesc& s = desc.symbols[i];
            const std::string path = "symbols[" + std::to_string(i) + "]";
            auto re = c.Re(s.match, path + ".match"); if (!re) return std::unexpected(re.error());
            if (s.nameGroup > (*re)->CaptureCount())
                return Fail(path, "\"name\" is group " + std::to_string(s.nameGroup) + " but the pattern has " +
                                  std::to_string((*re)->CaptureCount()) + " groups");
            data.symbols.push_back({ *re, s.nameGroup, s.kind });
        }
        data.desc = std::move(desc);
        return std::make_shared<const GrammarRules>(std::move(data));
    }

    GrammarSnapshot LinkGrammar(std::shared_ptr<const GrammarRules> rules, std::vector<GrammarSnapshot> embeds, std::uint64_t version)
    {
        // Fewer snapshots than names pads with nullptr (unresolved); more is a
        // caller bug -- reported, and the extras are dropped.
        const std::size_t names = rules->EmbedNames().size();
        (void)ARC_ENSURE(embeds.size() <= names, "LinkGrammar: more embed snapshots than the grammar has embed names (extras dropped)");
        embeds.resize(names);
        return std::make_shared<const CompiledGrammar>(std::move(rules), std::move(embeds), version);
    }

    GrammarSnapshot MakePlainTextGrammar(ScopeTable& scopes, std::uint64_t version)
    {
        GrammarDesc d;
        d.name = "Plain Text";
        d.scope = "text.plain";
        d.lineLocal = true;
        auto rules = CompileGrammarRules(std::move(d), scopes);
        return LinkGrammar(std::move(*rules), {}, version);   // a rule-less desc always compiles
    }
}
