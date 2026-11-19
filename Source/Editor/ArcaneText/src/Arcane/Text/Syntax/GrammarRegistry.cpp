#include <Arcane/Text/Syntax/GrammarRegistry.hpp>

#include <algorithm>
#include <cctype>
#include <fstream>
#include <iterator>
#include <utility>

namespace Arcane::Text
{
    namespace fs = std::filesystem;

    namespace
    {
        std::string Lower(std::string s)
        {
            std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            return s;
        }

        std::string ReadAll(const fs::path& p)
        {
            std::ifstream in(p, std::ios::binary);
            return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        }

        std::vector<fs::path> GrammarFiles(const fs::path& dir)
        {
            std::vector<fs::path> out;
            std::error_code ec;
            if (!fs::is_directory(dir, ec)) return out;
            for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec))
                if (it->is_regular_file(ec) && Lower(it->path().extension().string()) == ".arcsyntax") out.push_back(it->path());
            std::sort(out.begin(), out.end());
            return out;
        }

        bool SameFile(const fs::path& a, const fs::path& b)
        {
            std::error_code ec;
            return fs::weakly_canonical(a, ec) == fs::weakly_canonical(b, ec);
        }
    }

    GrammarRegistry::GrammarRegistry()
    {
        m_builtinPlain = MakePlainTextGrammar(m_scopes, m_nextVersion++);
        auto table = std::make_shared<Table>();
        table->plain = m_builtinPlain;
        table->grammars.emplace("Plain Text", m_builtinPlain);
        table->priority.push_back("Plain Text");
        m_table = std::move(table);
    }

    GrammarRegistry::~GrammarRegistry() = default;

    void GrammarRegistry::SetSearchDirs(std::vector<GrammarSearchDir> dirs) { m_dirs = std::move(dirs); }
    void GrammarRegistry::SetProblemSink(GrammarProblemSink sink) { m_sink = std::move(sink); }

    void GrammarRegistry::RegisterPluginGrammar(std::string owner, std::string label, std::string jsonText)
    {
        m_pluginTexts.push_back({ std::move(owner), std::move(label), std::move(jsonText) });
    }

    void GrammarRegistry::UnregisterPluginGrammars(std::string_view owner)
    {
        std::erase_if(m_pluginTexts, [owner](const PluginText& p) { return p.owner == owner; });
    }

    std::shared_ptr<const GrammarRegistry::Table> GrammarRegistry::Acquire() const
    {
        std::lock_guard lock(m_tableMutex);
        return m_table;
    }

    std::vector<GrammarRegistry::Source> GrammarRegistry::GatherSources() const
    {
        std::vector<Source> out;
        for (const GrammarSearchDir& d : m_dirs)
            for (const fs::path& f : GrammarFiles(d.dir))
                out.push_back({ f.generic_string(), f, ReadAll(f) });
        for (const PluginText& p : m_pluginTexts) out.push_back({ "plugin:" + p.owner + "/" + p.label, {}, p.text });
        return out;
    }

    GrammarRegistry::Signature GrammarRegistry::ScanSignature() const
    {
        Signature sig;
        for (const GrammarSearchDir& d : m_dirs)
            for (const fs::path& f : GrammarFiles(d.dir))
            {
                std::error_code ec;
                const std::uintmax_t size = fs::file_size(f, ec);
                const auto mtime = fs::last_write_time(f, ec);
                sig.emplace_back(f.generic_string(), size, static_cast<std::int64_t>(mtime.time_since_epoch().count()));
            }
        return sig;
    }

    void GrammarRegistry::Reload()
    {
        const std::shared_ptr<const Table> previous = Acquire();   // this thread is the only writer
        // The signature is taken BEFORE the sources are read: a save landing in
        // between then costs one extra reload instead of a lost update.
        Signature signature = ScanSignature();
        const std::vector<Source> sources = GatherSources();
        std::map<std::string, std::vector<GrammarProblem>> problems;
        std::map<std::string, Entry, std::less<>> entries;
        std::unordered_map<std::string, std::shared_ptr<const GrammarRules>> usedRules;

        for (std::size_t i = 0; i < sources.size(); ++i)
        {
            const Source& src = sources[i];
            const std::string key = "text.grammar:" + src.label;
            std::shared_ptr<const GrammarRules> rules;
            if (const auto cached = m_rulesByText.find(src.text); cached != m_rulesByText.end())
                rules = cached->second;
            else
            {
                auto desc = ParseGrammar(src.text);
                if (!desc)
                {
                    problems[key].push_back({ GrammarProblem::Kind::Invalid, src.label, {}, desc.error().rulePath, desc.error().message });
                    continue;   // name unknown: an earlier grammar of that name stays
                }
                const std::string name = desc->name;
                Claim claim;
                claim.files = desc->files;
                claim.firstLineText = desc->firstLine;
                if (!desc->firstLine.empty())
                    if (auto re = Regex::Compile(desc->firstLine)) claim.firstLine = std::move(*re);
                auto compiled = CompileGrammarRules(std::move(*desc), m_scopes);
                if (!compiled)
                {
                    problems[key].push_back({ GrammarProblem::Kind::Invalid, src.label, name, compiled.error().rulePath,
                                              compiled.error().message });
                    entries.insert_or_assign(name, Entry{ nullptr, i, std::move(claim) });   // named but broken -> Plain Text (spec s4.1)
                    continue;
                }
                rules = std::move(*compiled);
            }
            usedRules.emplace(src.text, rules);
            Claim claim;
            claim.files = rules->Desc().files;
            claim.firstLineText = rules->Desc().firstLine;
            claim.firstLine = rules->FirstLine();
            entries.insert_or_assign(rules->Name(), Entry{ rules, i, std::move(claim) });
        }
        m_rulesByText = std::move(usedRules);

        // Plain Text first: a broken grammar resolves to it (spec s4.1). A
        // valid "Plain Text" file overrides the built-in one (linked below,
        // before anything else).
        GrammarSnapshot plain = m_builtinPlain;

        // Link in dependency order; a grammar is linked after everything it
        // embeds. An embed that would close a cycle (A -> B -> A, or A -> A)
        // is left unresolved (nullptr) and reported, so snapshots form a DAG:
        // no shared_ptr cycle, and the tokenizer never recurses through one.
        std::map<std::string, GrammarSnapshot, std::less<>> linked;
        std::vector<std::string> visiting;
        std::function<GrammarSnapshot(const std::string&)> link = [&](const std::string& name) -> GrammarSnapshot {
            if (const auto it = linked.find(name); it != linked.end()) return it->second;
            const auto e = entries.find(name);
            if (e == entries.end()) return nullptr;
            if (!e->second.rules) return linked.emplace(name, plain).first->second;
            const std::string key = "text.grammar:" + sources[e->second.sourceIndex].label;
            if (std::find(visiting.begin(), visiting.end(), name) != visiting.end()) return nullptr;   // callers check for the cycle first
            visiting.push_back(name);
            const GrammarRules& rules = *e->second.rules;
            std::vector<GrammarSnapshot> embeds;
            for (const std::string& target : rules.EmbedNames())
            {
                const bool cyclic = std::find(visiting.begin(), visiting.end(), target) != visiting.end();
                GrammarSnapshot s = cyclic ? nullptr : link(target);
                if (!s)
                    problems[key].push_back({ GrammarProblem::Kind::EmbedMissing, sources[e->second.sourceIndex].label, name, {},
                                              cyclic ? "embed \"" + target + "\" forms an embed cycle; its content draws unhighlighted"
                                                     : "embed target \"" + target + "\" is not a loaded grammar" });
                embeds.push_back(std::move(s));
            }
            visiting.pop_back();
            GrammarSnapshot snap;
            if (const auto prev = previous->grammars.find(name); prev != previous->grammars.end() && prev->second &&
                prev->second->RulesPtr() == e->second.rules && prev->second->Embeds() == embeds)
                snap = prev->second;   // unchanged: keep the snapshot and its version
            else
                snap = LinkGrammar(e->second.rules, std::move(embeds), m_nextVersion++);
            return linked.emplace(name, std::move(snap)).first->second;
        };
        if (const auto pt = entries.find("Plain Text"); pt != entries.end() && pt->second.rules) plain = link("Plain Text");
        linked.insert_or_assign("Plain Text", plain);
        for (const auto& [name, entry] : entries) link(name);

        // Priority: the winning entry's source order (later = higher).
        std::vector<std::pair<std::size_t, std::string>> order;
        for (const auto& [name, entry] : entries) order.emplace_back(entry.sourceIndex, name);
        std::sort(order.begin(), order.end());
        std::vector<std::string> priority{ "Plain Text" };
        for (const auto& [index, name] : order)
            if (name != "Plain Text") priority.push_back(name);

        // A change of detection order alone (the same texts moved between
        // search entries) also counts: Detect answers differently then.
        std::map<std::string, Claim, std::less<>> claims;
        for (const auto& [name, entry] : entries) claims.emplace(name, entry.claim);
        bool claimsChanged = claims.size() != previous->claims.size();
        if (!claimsChanged)
        {
            auto b = previous->claims.cbegin();
            for (auto a = claims.cbegin(); a != claims.cend(); ++a, ++b)
                if (a->first != b->first || !a->second.SameAs(b->second)) { claimsChanged = true; break; }
        }
        const bool changed = linked != previous->grammars || priority != previous->priority || claimsChanged;
        if (changed)
        {
            auto table = std::make_shared<Table>();
            table->grammars = std::move(linked);
            table->priority = std::move(priority);
            table->claims = std::move(claims);
            table->plain = std::move(plain);
            std::shared_ptr<const Table> retired;   // the old table dies outside the lock
            {
                std::lock_guard lock(m_tableMutex);
                retired = std::exchange(m_table, std::move(table));
            }
            m_generation.fetch_add(1, std::memory_order_release);
        }
        m_signature = std::move(signature);
        Publish(std::move(problems));
        RetireStaleLimitRows();
    }

    void GrammarRegistry::Publish(std::map<std::string, std::vector<GrammarProblem>> problems)
    {
        std::set<std::string> keys;
        for (const auto& [key, rows] : problems) keys.insert(key);
        if (m_sink)
        {
            for (const std::string& old : m_publishedKeys)
                if (!keys.contains(old)) m_sink(old, {});
            for (const auto& [key, rows] : problems) m_sink(key, rows);
        }
        m_publishedKeys = std::move(keys);
    }

    bool GrammarRegistry::NotifySaved(const fs::path& file)
    {
        if (Lower(file.extension().string()) != ".arcsyntax") return false;
        for (const GrammarSearchDir& d : m_dirs)
            if (SameFile(file.parent_path(), d.dir))
            {
                Reload();
                return true;
            }
        return false;
    }

    bool GrammarRegistry::PollChanges()
    {
        if (ScanSignature() == m_signature) return false;
        Reload();
        return true;
    }

    GrammarSnapshot GrammarRegistry::Find(std::string_view name) const
    {
        const std::shared_ptr<const Table> table = Acquire();
        const auto it = table->grammars.find(name);
        return it == table->grammars.end() ? nullptr : it->second;
    }

    GrammarSnapshot GrammarRegistry::PlainText() const { return Acquire()->plain; }

    std::vector<std::string> GrammarRegistry::Names() const
    {
        const std::shared_ptr<const Table> table = Acquire();
        std::vector<std::string> out;
        for (const auto& [name, snap] : table->grammars) out.push_back(name);
        return out;   // std::map order: sorted
    }

    GrammarSnapshot GrammarRegistry::Detect(const fs::path& file, std::string_view firstLine,
                                            std::span<const LanguageOverride> overrides) const
    {
        // One table for the whole decision: a reload in between cannot make
        // the steps disagree.
        const std::shared_ptr<const Table> table = Acquire();
        const auto find = [&table](std::string_view name) -> GrammarSnapshot {
            const auto it = table->grammars.find(name);
            return it == table->grammars.end() ? nullptr : it->second;
        };
        const std::string ext = NormaliseExtension(file.extension().string());
        const std::string base = Lower(file.filename().string());
        // 1. The language picker's memory for this extension (see the task text for why it is first).
        if (!ext.empty())
            for (const LanguageOverride& o : overrides)
                if (o.extension == ext)
                    if (GrammarSnapshot g = find(o.grammar)) return g;
        // 2. `files`: the whole file name, then the extension; later search entries first.
        for (const bool wholeName : { true, false })
            for (auto it = table->priority.rbegin(); it != table->priority.rend(); ++it)
            {
                const GrammarSnapshot g = find(*it);
                const auto claim = table->claims.find(*it);
                if (!g || claim == table->claims.end()) continue;
                for (const std::string& f : claim->second.files)
                    if (wholeName ? f == base : (!ext.empty() && f == ext)) return g;   // a broken grammar's g is Plain Text
            }
        // 3. firstLine. A MatchScratch belongs to one thread (spec s4.2) and
        // Detect may run on any thread, so the scratch is this call's own.
        if (!firstLine.empty())
        {
            MatchScratch scratch{ RegexLimits{} };
            for (auto it = table->priority.rbegin(); it != table->priority.rend(); ++it)
            {
                const GrammarSnapshot g = find(*it);
                const auto claim = table->claims.find(*it);
                if (g && claim != table->claims.end() && claim->second.firstLine &&
                    scratch.Match(*claim->second.firstLine, firstLine, 0) == MatchStatus::Match)
                    return g;
            }
        }
        return table->plain;
    }

    void GrammarRegistry::RegexLimitHit(const CompiledGrammar& grammar, std::uint32_t ruleIndex, std::string_view which)
    {
        std::lock_guard lock(m_limitMutex);
        if (!m_limitSeen.emplace(grammar.grammarVersion(), ruleIndex, std::string(which)).second) return;
        const CompiledRule& r = grammar.Rules().Rule(ruleIndex);
        m_limitQueue.push_back({ grammar.grammarVersion(),
                                 { GrammarProblem::Kind::RegexLimit, grammar.Name(), grammar.Name(), r.path + "." + std::string(which),
                                   "the regex match limit was hit; the rule is skipped for that line "
                                   "(raise editor.text.regexMatchLimit or simplify the pattern)" } });
    }

    bool GrammarRegistry::IsCurrent(const std::string& name, std::uint64_t grammarVersion) const
    {
        const GrammarSnapshot g = Find(name);
        return g && g->grammarVersion() == grammarVersion;
    }

    void GrammarRegistry::PublishLimitRows(const std::string& name)
    {
        const auto it = m_limitRows.find(name);
        std::vector<GrammarProblem> rows;
        if (it != m_limitRows.end())
            for (const LimitRow& r : it->second) rows.push_back(r.problem);
        if (rows.empty() && it != m_limitRows.end()) m_limitRows.erase(it);
        if (m_sink) m_sink("text.grammar.limit:" + name, rows);   // empty = retract (publication-group semantics)
    }

    void GrammarRegistry::RetireStaleLimitRows()
    {
        {
            // Forget the once-only keys of versions no grammar publishes any more, so the set stays bounded.
            std::set<std::uint64_t> live;
            for (const auto& [name, snap] : Acquire()->grammars)
                if (snap) live.insert(snap->grammarVersion());
            std::lock_guard lock(m_limitMutex);
            std::erase_if(m_limitSeen, [&live](const auto& key) { return !live.contains(std::get<0>(key)); });
        }
        std::vector<std::string> changed;
        for (auto& [name, rows] : m_limitRows)
        {
            const std::size_t before = rows.size();
            std::erase_if(rows, [&](const LimitRow& r) { return !IsCurrent(name, r.grammarVersion); });
            if (rows.size() != before) changed.push_back(name);
        }
        for (const std::string& name : changed) PublishLimitRows(name);
    }

    void GrammarRegistry::PumpProblems()
    {
        std::vector<LimitRow> fresh;
        {
            std::lock_guard lock(m_limitMutex);
            fresh.swap(m_limitQueue);
        }
        if (fresh.empty()) return;
        std::set<std::string> touched;
        for (LimitRow& r : fresh)
        {
            if (!IsCurrent(r.problem.grammar, r.grammarVersion)) continue;   // reported against a replaced snapshot
            touched.insert(r.problem.grammar);
            m_limitRows[r.problem.grammar].push_back(std::move(r));
        }
        for (const std::string& g : touched) PublishLimitRows(g);
    }
}
