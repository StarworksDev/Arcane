#include <catch2/catch_test_macros.hpp>

#include "Helpers/TestEnvironment.hpp"
#include <Arcane/Text/Syntax/GrammarRegistry.hpp>
#include <Arcane/Text/Syntax/StateTable.hpp>
#include <Arcane/Text/Syntax/Tokenizer.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <fstream>
#include <map>
#include <memory>
#include <string>
#include <thread>

using namespace Arcane::Text;
namespace fs = std::filesystem;

namespace
{
    std::string Grammar(std::string_view name, std::string_view files, std::string_view extra = {},
                        std::string_view patterns = "[]")
    {
        return R"({"format":"arcsyntax","version":1,"name":")" + std::string(name) + R"(","scope":"source.x",)" +
               R"("files":)" + std::string(files) + "," + std::string(extra) + R"("patterns":)" + std::string(patterns) + "}";
    }

    void Write(const fs::path& p, std::string_view text)
    {
        fs::create_directories(p.parent_path());
        std::ofstream out(p, std::ios::binary | std::ios::trunc);
        out << text;
    }

    struct Problems
    {
        std::map<std::string, std::vector<GrammarProblem>> byKey;
        GrammarProblemSink Sink()
        {
            return [this](std::string_view key, std::span<const GrammarProblem> rows) {
                if (rows.empty()) byKey.erase(std::string(key));
                else byKey[std::string(key)] = std::vector<GrammarProblem>(rows.begin(), rows.end());
            };
        }
    };

    struct Dirs
    {
        Arcane::Test::TempDir root{ "grammar_registry" };
        fs::path engine = root.path / "engine";
        fs::path project = root.path / "project";
        fs::path plugin = root.path / "plugin" / "Syntaxes";
        std::vector<GrammarSearchDir> All() const
        {
            return { { engine, GrammarOrigin::Engine }, { project, GrammarOrigin::Project }, { plugin, GrammarOrigin::Plugin } };
        }
    };
}

TEST_CASE("GrammarRegistry: loads each search dir, later entries override by name", "[text-registry]")
{
    Dirs d;
    Write(d.engine / "Json.arcsyntax", Grammar("JSON", R"([".json"])"));
    Write(d.engine / "Ini.arcsyntax", Grammar("INI", R"([".ini"])"));
    Write(d.engine / "tests" / "sample.arcsyntax", Grammar("Hidden", "[]"));   // not loaded: non-recursive
    Write(d.project / "Ini.arcsyntax", Grammar("INI", R"([".ini", ".cfg"])"));
    GrammarRegistry reg;
    reg.SetSearchDirs(d.All());
    reg.Reload();
    CHECK(reg.Names() == std::vector<std::string>{ "INI", "JSON", "Plain Text" });
    REQUIRE(reg.Find("INI") != nullptr);
    CHECK(reg.Find("INI")->Rules().Desc().files.size() == 2u);   // the project's
    CHECK(reg.Find("Hidden") == nullptr);
    CHECK(reg.PlainText()->Name() == "Plain Text");
}

TEST_CASE("GrammarRegistry: unparsable files and invalid grammars become Problems rows", "[text-registry]")
{
    Dirs d;
    Write(d.engine / "Json.arcsyntax", Grammar("JSON", R"([".json"])"));
    Write(d.project / "Broken.arcsyntax", "{ this is not json");
    Write(d.project / "Json.arcsyntax", Grammar("JSON", R"([".json"])", "", R"([{"match":"(oops"}])"));
    Problems p;
    GrammarRegistry reg;
    reg.SetProblemSink(p.Sink());
    reg.SetSearchDirs(d.All());
    reg.Reload();
    const std::string brokenKey = "text.grammar:" + (d.project / "Broken.arcsyntax").generic_string();
    const std::string jsonKey = "text.grammar:" + (d.project / "Json.arcsyntax").generic_string();
    REQUIRE(p.byKey.contains(brokenKey));
    CHECK(p.byKey[brokenKey][0].kind == GrammarProblem::Kind::Invalid);
    CHECK(p.byKey[brokenKey][0].message.find("not valid JSON") != std::string::npos);
    REQUIRE(p.byKey.contains(jsonKey));
    CHECK(p.byKey[jsonKey][0].grammar == "JSON");
    CHECK(p.byKey[jsonKey][0].rulePath == "patterns[0].match");
    CHECK(reg.Find("JSON") == reg.PlainText());   // a named-but-broken override shows as Plain Text (spec s4.1)

    // Fixing the file retracts its row (an empty publish for that key).
    Write(d.project / "Json.arcsyntax", Grammar("JSON", R"([".json"])"));
    reg.Reload();
    CHECK_FALSE(p.byKey.contains(jsonKey));
    CHECK(reg.Find("JSON") != reg.PlainText());
}

TEST_CASE("GrammarRegistry: detection -- remembered choice, file name, extension, firstLine, Plain Text", "[text-registry]")
{
    Dirs d;
    Write(d.engine / "Json.arcsyntax", Grammar("JSON", R"([".json", ".meta"])", R"("firstLine":"^\\s*[\\[{]",)"));
    Write(d.engine / "Shell.arcsyntax", Grammar("Shell", R"([".sh", ".bashrc"])", R"("firstLine":"^#!.*\\bbash\\b",)"));
    Write(d.engine / "Ini.arcsyntax", Grammar("INI", R"([".ini", ".cfg"])"));
    Write(d.project / "Cfg.arcsyntax", Grammar("ProjectCfg", R"([".cfg"])"));
    GrammarRegistry reg;
    reg.SetSearchDirs(d.All());
    reg.Reload();
    CHECK(reg.Detect("a/b.JSON", "", {})->Name() == "JSON");
    CHECK(reg.Detect("a/b.meta", "", {})->Name() == "JSON");
    CHECK(reg.Detect("home/.bashrc", "", {})->Name() == "Shell");            // whole file name
    CHECK(reg.Detect("x.cfg", "", {})->Name() == "ProjectCfg");              // later search entry wins the extension
    CHECK(reg.Detect("script", "#!/usr/bin/env bash", {})->Name() == "Shell");   // firstLine
    CHECK(reg.Detect("data.txt", "{ \"a\": 1 }", {})->Name() == "JSON");
    CHECK(reg.Detect("notes.unknown", "hello", {}) == reg.PlainText());
    const std::vector<LanguageOverride> remembered{ { ".cfg", "INI" }, { ".txt", "Missing" } };
    CHECK(reg.Detect("x.cfg", "", remembered)->Name() == "INI");             // the picker's memory first
    CHECK(reg.Detect("x.txt", "", remembered) == reg.PlainText());           // a remembered name that is gone is ignored
}

TEST_CASE("GrammarRegistry: plugin grammars -- directories and registered texts, later wins", "[text-registry]")
{
    Dirs d;
    Write(d.engine / "Ini.arcsyntax", Grammar("INI", R"([".ini"])"));
    Write(d.plugin / "Ini.arcsyntax", Grammar("INI", R"([".ini", ".plug"])"));
    GrammarRegistry reg;
    reg.SetSearchDirs(d.All());
    reg.RegisterPluginGrammar("my.plugin", "Lang", Grammar("PluginLang", R"([".pl1"])"));
    reg.Reload();
    CHECK(reg.Find("INI")->Rules().Desc().files.size() == 2u);
    REQUIRE(reg.Find("PluginLang") != nullptr);
    CHECK(reg.Detect("a.pl1", "", {})->Name() == "PluginLang");
    reg.UnregisterPluginGrammars("my.plugin");
    reg.Reload();
    CHECK(reg.Find("PluginLang") == nullptr);
}

TEST_CASE("GrammarRegistry: unchanged grammars keep their snapshot; a change relinks its embedders only", "[text-registry]")
{
    Dirs d;
    Write(d.engine / "Inner.arcsyntax", Grammar("Inner", R"([".in"])"));
    Write(d.engine / "Outer.arcsyntax", Grammar("Outer", R"([".out"])", "", R"([{"begin":"<<","end":">>","embed":"Inner"}])"));
    Write(d.engine / "Other.arcsyntax", Grammar("Other", R"([".oth"])"));
    GrammarRegistry reg;
    reg.SetSearchDirs(d.All());
    reg.Reload();
    const GrammarSnapshot inner = reg.Find("Inner"), outer = reg.Find("Outer"), other = reg.Find("Other");
    const std::uint64_t gen = reg.Generation();
    CHECK(outer->Embed(0) == inner);

    reg.Reload();   // nothing changed
    CHECK(reg.Find("Inner") == inner);
    CHECK(reg.Find("Outer") == outer);
    CHECK(reg.Generation() == gen);

    Write(d.engine / "Inner.arcsyntax", Grammar("Inner", R"([".in", ".inner"])"));
    reg.Reload();
    CHECK(reg.Find("Inner") != inner);
    CHECK(reg.Find("Inner")->grammarVersion() > inner->grammarVersion());
    CHECK(reg.Find("Outer") != outer);                        // relinked to the new Inner
    CHECK(reg.Find("Outer")->RulesPtr() == outer->RulesPtr()); // without recompiling its regexes
    CHECK(reg.Find("Other") == other);                        // untouched
    CHECK(reg.Generation() > gen);
    CHECK(outer->Embed(0) == inner);                          // the old snapshot is intact for whoever holds it
}

TEST_CASE("GrammarRegistry: a missing embed target and an embed cycle are Warnings, not crashes", "[text-registry]")
{
    Dirs d;
    Write(d.engine / "A.arcsyntax", Grammar("A", R"([".a"])", "", R"([{"begin":"<","end":">","embed":"B"},{"begin":"\\{","end":"\\}","embed":"Nope"}])"));
    Write(d.engine / "B.arcsyntax", Grammar("B", R"([".b"])", "", R"([{"begin":"<","end":">","embed":"A"}])"));
    Problems p;
    GrammarRegistry reg;
    reg.SetProblemSink(p.Sink());
    reg.SetSearchDirs(d.All());
    reg.Reload();
    const std::string aKey = "text.grammar:" + (d.engine / "A.arcsyntax").generic_string();
    REQUIRE(p.byKey.contains(aKey));
    bool sawMissing = false, sawCycle = false;
    for (const auto& [key, rows] : p.byKey)
        for (const GrammarProblem& g : rows)
        {
            sawMissing |= g.kind == GrammarProblem::Kind::EmbedMissing && g.message.find("Nope") != std::string::npos;
            sawCycle |= g.kind == GrammarProblem::Kind::EmbedMissing && g.message.find("cycle") != std::string::npos;
        }
    CHECK(sawMissing);
    CHECK(sawCycle);
    const GrammarSnapshot a = reg.Find("A");
    REQUIRE(a != nullptr);
    CHECK(a->Embed(1) == nullptr);   // "Nope"
}

TEST_CASE("GrammarRegistry: NotifySaved and PollChanges reload; unrelated paths do not", "[text-registry]")
{
    Dirs d;
    Write(d.engine / "Ini.arcsyntax", Grammar("INI", R"([".ini"])"));
    GrammarRegistry reg;
    reg.SetSearchDirs(d.All());
    reg.Reload();
    CHECK_FALSE(reg.PollChanges());
    Write(d.project / "Toml.arcsyntax", Grammar("TOML", R"([".toml"])"));
    CHECK(reg.PollChanges());
    CHECK(reg.Find("TOML") != nullptr);
    CHECK_FALSE(reg.NotifySaved(d.root.path / "elsewhere" / "Toml.arcsyntax"));
    CHECK_FALSE(reg.NotifySaved(d.project / "notes.txt"));
    Write(d.project / "Toml.arcsyntax", Grammar("TOML", R"([".toml", ".tml"])"));
    CHECK(reg.NotifySaved(d.project / "Toml.arcsyntax"));
    CHECK(reg.Find("TOML")->Rules().Desc().files.size() == 2u);
}

TEST_CASE("GrammarRegistry: regex-limit hits from any thread are reported once and published on the UI thread", "[text-registry]")
{
    Dirs d;
    Write(d.engine / "Bad.arcsyntax", Grammar("Bad", R"([".bad"])", "", R"([{"match":"(a+)+$"}])"));
    Problems p;
    GrammarRegistry reg;
    reg.SetProblemSink(p.Sink());
    reg.SetSearchDirs(d.All());
    reg.Reload();
    const GrammarSnapshot bad = reg.Find("Bad");
    std::thread worker([&] { for (int i = 0; i < 5; ++i) reg.RegexLimitHit(*bad, 0, "match"); });
    worker.join();
    reg.RegexLimitHit(*bad, 0, "match");
    CHECK(p.byKey.empty());   // nothing published off the UI thread
    reg.PumpProblems();
    REQUIRE(p.byKey.contains("text.grammar.limit:Bad"));
    REQUIRE(p.byKey["text.grammar.limit:Bad"].size() == 1u);
    CHECK(p.byKey["text.grammar.limit:Bad"][0].rulePath == "patterns[0].match");
    CHECK(p.byKey["text.grammar.limit:Bad"][0].kind == GrammarProblem::Kind::RegexLimit);
}

TEST_CASE("GrammarRegistry: regex-limit rows belong to one grammar version -- a reload retracts them, no pile-up", "[text-registry]")
{
    Dirs d;
    Write(d.engine / "Bad.arcsyntax", Grammar("Bad", R"([".bad"])", "", R"([{"match":"(a+)+$"}])"));
    Problems p;
    GrammarRegistry reg;
    reg.SetProblemSink(p.Sink());
    reg.SetSearchDirs(d.All());
    reg.Reload();
    const GrammarSnapshot v1 = reg.Find("Bad");
    reg.RegexLimitHit(*v1, 0, "match");
    reg.PumpProblems();
    REQUIRE(p.byKey["text.grammar.limit:Bad"].size() == 1u);

    // An edited (still catastrophic) grammar is a new version: the old row goes, the new version reports afresh.
    Write(d.engine / "Bad.arcsyntax", Grammar("Bad", R"([".bad", ".worse"])", "", R"([{"match":"(a+)+$"}])"));
    reg.Reload();
    CHECK_FALSE(p.byKey.contains("text.grammar.limit:Bad"));   // retracted with its version
    const GrammarSnapshot v2 = reg.Find("Bad");
    REQUIRE(v2 != v1);
    reg.RegexLimitHit(*v1, 0, "match");   // a worker still running the old snapshot: dropped
    reg.RegexLimitHit(*v2, 0, "match");
    reg.PumpProblems();
    REQUIRE(p.byKey.contains("text.grammar.limit:Bad"));
    CHECK(p.byKey["text.grammar.limit:Bad"].size() == 1u);    // one row, not one per version

    // The fixed grammar: its row is gone after the reload and stays gone.
    Write(d.engine / "Bad.arcsyntax", Grammar("Bad", R"([".bad"])", "", R"([{"match":"a+$"}])"));
    reg.Reload();
    CHECK_FALSE(p.byKey.contains("text.grammar.limit:Bad"));
    reg.PumpProblems();
    CHECK_FALSE(p.byKey.contains("text.grammar.limit:Bad"));

    // An unchanged reload keeps a current row.
    reg.RegexLimitHit(*reg.Find("Bad"), 0, "match");
    reg.PumpProblems();
    REQUIRE(p.byKey.contains("text.grammar.limit:Bad"));
    reg.Reload();
    CHECK(p.byKey.contains("text.grammar.limit:Bad"));
}

// ---- Ledger carries (atomic publish, embed cycles as values, Plain Text fallback, finite embed chains) ----

namespace
{
    // Walks every embed path from `g`; fails (returns false) when a grammar name repeats on one path or a
    // reachable snapshot is not the one the registry publishes for its name (a stale snapshot kept alive
    // through a reused embedder would be exactly that).
    bool EmbedChainsAreFiniteAndCurrent(const GrammarRegistry& reg, const GrammarSnapshot& g, std::vector<std::string>& path)
    {
        if (!g) return true;
        if (std::find(path.begin(), path.end(), g->Name()) != path.end()) return false;
        if (reg.Find(g->Name()) != g) return false;
        path.push_back(g->Name());
        bool ok = true;
        for (const GrammarSnapshot& e : g->Embeds()) ok = ok && EmbedChainsAreFiniteAndCurrent(reg, e, path);
        path.pop_back();
        return ok;
    }
}

TEST_CASE("GrammarRegistry: a reader thread acquires whole snapshots while Reload publishes -- no torn read", "[text-registry]")
{
    Dirs d;
    Write(d.engine / "Outer.arcsyntax", Grammar("Outer", R"j([".out"])j", "", R"j([{"begin":"<<","end":">>","embed":"Inner"}])j"));
    GrammarRegistry reg;
    reg.SetSearchDirs(d.All());
    // Padding: a bigger table makes the old table's teardown -- the window an unguarded publish would expose -- longer.
    // Every pad carries a firstLine that never matches, so Detect(..., "#!/bin/sh") really runs scratch.Match
    // for each of them on whichever thread calls it (a shared mutable MatchScratch would race here).
    for (int i = 0; i < 40; ++i)
        reg.RegisterPluginGrammar("pad", "P" + std::to_string(i),
                                  Grammar("Pad" + std::to_string(i), "[\".p" + std::to_string(i) + "\"]", R"j("firstLine":"^\\x01never",)j"));
    const std::string innerA = Grammar("Inner", R"j([".in"])j");
    const std::string innerB = Grammar("Inner", R"j([".in", ".inner"])j");
    reg.RegisterPluginGrammar("toggle", "Inner", innerA);
    reg.Reload();
    const std::size_t nameCount = reg.Names().size();
    REQUIRE(nameCount == 43u);   // 40 pads + Inner + Outer + Plain Text
    const std::uint64_t gen0 = reg.Generation();

    std::atomic<bool> stop{ false };
    std::atomic<std::uint64_t> reads{ 0 }, torn{ 0 };
    std::thread reader([&] {
        std::uint64_t lastGen = 0;
        while (!stop.load(std::memory_order_acquire))
        {
            const std::uint64_t gen = reg.Generation();
            const GrammarSnapshot inner = reg.Find("Inner");
            const GrammarSnapshot outer = reg.Find("Outer");
            const GrammarSnapshot byExt = reg.Detect("x.out", "", {});
            const GrammarSnapshot byLine = reg.Detect("script", "#!/bin/sh", {});   // a firstLine pass on this thread
            const GrammarSnapshot plain = reg.PlainText();
            const std::vector<std::string> names = reg.Names();
            const std::size_t files = inner ? inner->Rules().Desc().files.size() : 0;
            const bool ok = gen >= lastGen && inner && inner->Name() == "Inner" && (files == 1 || files == 2) && outer &&
                            outer->Embed(0) && outer->Embed(0)->Name() == "Inner" && byExt && byExt->Name() == "Outer" &&
                            byLine && byLine->Name() == "Plain Text" && plain && plain->Name() == "Plain Text" &&
                            names.size() == nameCount;
            if (!ok) torn.fetch_add(1);
            lastGen = gen;
            reads.fetch_add(1, std::memory_order_release);
        }
    });
    while (reads.load(std::memory_order_acquire) == 0) std::this_thread::yield();   // the reader runs before the first swap

    constexpr int kReloads = 300;
    for (int i = 0; i < kReloads; ++i)
    {
        reg.UnregisterPluginGrammars("toggle");
        reg.RegisterPluginGrammar("toggle", "Inner", i % 2 == 0 ? innerB : innerA);
        reg.Reload();
        const GrammarSnapshot byLine = reg.Detect("script", "#!/bin/sh", {});   // a firstLine Detect on the UI thread too
        if (!byLine || byLine->Name() != "Plain Text") torn.fetch_add(1);
    }
    const std::uint64_t readsDuringReloads = reads.load();
    stop.store(true, std::memory_order_release);
    reader.join();
    CHECK(torn.load() == 0u);
    CHECK(readsDuringReloads > 1u);
    CHECK(reg.Generation() == gen0 + kReloads);   // every toggle published a new table
}

TEST_CASE("GrammarRegistry: embed cycles (A->B->A, self-embed) are Warning rows and values -- no shared_ptr cycle, no hang", "[text-registry]")
{
    Dirs d;
    Write(d.engine / "A.arcsyntax", Grammar("A", R"j([".a"])j", "", R"j([{"begin":"<","end":">","embed":"B"}])j"));
    Write(d.engine / "B.arcsyntax", Grammar("B", R"j([".b"])j", "", R"j([{"begin":"\\[","end":"\\]","embed":"A"}])j"));
    Write(d.engine / "Self.arcsyntax", Grammar("Self", R"j([".self"])j", "", R"j([{"begin":"\\(","end":"\\)","embed":"Self"}])j"));
    const std::string aKey = "text.grammar:" + (d.engine / "A.arcsyntax").generic_string();
    const std::string bKey = "text.grammar:" + (d.engine / "B.arcsyntax").generic_string();
    const std::string selfKey = "text.grammar:" + (d.engine / "Self.arcsyntax").generic_string();
    Problems p;
    std::weak_ptr<const CompiledGrammar> weakA, weakB, weakSelf;
    {
        GrammarRegistry reg;
        reg.SetProblemSink(p.Sink());
        reg.SetSearchDirs(d.All());
        reg.Reload();
        const GrammarSnapshot a = reg.Find("A"), b = reg.Find("B"), self = reg.Find("Self");
        REQUIRE(a != nullptr);
        REQUIRE(b != nullptr);
        REQUIRE(self != nullptr);
        // Grammars link in name order: A first, so B's embed of A is the edge that would close the cycle.
        CHECK(a->Embed(0) == b);
        CHECK(b->Embed(0) == nullptr);
        CHECK(self->Embed(0) == nullptr);

        CHECK_FALSE(p.byKey.contains(aKey));   // A's own embed resolved
        REQUIRE(p.byKey.contains(bKey));
        REQUIRE(p.byKey[bKey].size() == 1u);
        CHECK(p.byKey[bKey][0].kind == GrammarProblem::Kind::EmbedMissing);
        CHECK(p.byKey[bKey][0].grammar == "B");
        CHECK(p.byKey[bKey][0].message.find("\"A\"") != std::string::npos);
        CHECK(p.byKey[bKey][0].message.find("cycle") != std::string::npos);
        REQUIRE(p.byKey.contains(selfKey));
        REQUIRE(p.byKey[selfKey].size() == 1u);
        CHECK(p.byKey[selfKey][0].kind == GrammarProblem::Kind::EmbedMissing);
        CHECK(p.byKey[selfKey][0].message.find("\"Self\"") != std::string::npos);
        CHECK(p.byKey[selfKey][0].message.find("cycle") != std::string::npos);

        // An unchanged reload keeps every snapshot (the cut edge does not defeat reuse) and re-reports the rows.
        const std::uint64_t gen = reg.Generation();
        reg.Reload();
        CHECK(reg.Find("A") == a);
        CHECK(reg.Find("B") == b);
        CHECK(reg.Find("Self") == self);
        CHECK(reg.Generation() == gen);
        CHECK(p.byKey.contains(bKey));
        CHECK(p.byKey.contains(selfKey));

        // Tokenizing through the chain terminates: A's "<" enters B, B's "[" opens a region whose embed is unresolved.
        StateTable states;
        MatchScratch scratch{ RegexLimits{} };
        Tokenizer viaA(*a, states, scratch);
        CHECK(viaA.TokenizeLine("x<y[z]w>v", StateTable::kRoot).endState == StateTable::kRoot);
        Tokenizer viaSelf(*self, states, scratch);
        CHECK(viaSelf.TokenizeLine("((((x))))", StateTable::kRoot).endState == StateTable::kRoot);

        weakA = a;
        weakB = b;
        weakSelf = self;
    }
    // The registry and every local holder are gone: a shared_ptr cycle would keep these alive.
    CHECK(weakA.expired());
    CHECK(weakB.expired());
    CHECK(weakSelf.expired());
}

TEST_CASE("GrammarRegistry: reloads never chain a grammar back to an older snapshot of itself -- embed chains stay finite", "[text-registry]")
{
    Dirs d;
    Write(d.engine / "A.arcsyntax", Grammar("A", R"j([".a"])j", "", R"j([{"begin":"<","end":">","embed":"B"}])j"));
    Write(d.engine / "B.arcsyntax", Grammar("B", R"j([".b"])j", "", R"j([{"begin":"\\[","end":"\\]","embed":"A"}])j"));
    Write(d.engine / "C.arcsyntax", Grammar("C", R"j([".c"])j", "", R"j([{"begin":"\\{","end":"\\}","embed":"A"}])j"));
    GrammarRegistry reg;
    reg.SetSearchDirs(d.All());
    const auto allFinite = [&reg] {
        for (const std::string& name : reg.Names())
        {
            std::vector<std::string> path;
            if (!EmbedChainsAreFiniteAndCurrent(reg, reg.Find(name), path)) return false;
        }
        return true;
    };
    reg.Reload();
    CHECK(allFinite());
    const GrammarSnapshot a1 = reg.Find("A"), b1 = reg.Find("B");
    REQUIRE(b1->Embed(0) == nullptr);   // the cut edge

    // Edit A: A is relinked and so is C (its embedder); B, which embeds A only through the cut edge, keeps
    // its snapshot -- and that snapshot still holds no A, old or new.
    Write(d.engine / "A.arcsyntax", Grammar("A", R"j([".a", ".aa"])j", "", R"j([{"begin":"<","end":">","embed":"B"}])j"));
    reg.Reload();
    CHECK(reg.Find("A") != a1);
    CHECK(reg.Find("B")->Embed(0) == nullptr);
    CHECK(reg.Find("C")->Embed(0) == reg.Find("A"));
    CHECK(allFinite());

    // Edit B: B (and A, its embedder) relink; A's new snapshot must embed the NEW B, never b1.
    Write(d.engine / "B.arcsyntax", Grammar("B", R"j([".b", ".bb"])j", "", R"j([{"begin":"\\[","end":"\\]","embed":"A"}])j"));
    reg.Reload();
    CHECK(reg.Find("B") != b1);
    CHECK(reg.Find("A")->Embed(0) == reg.Find("B"));
    CHECK(allFinite());

    // Drop the cycle (B embeds C instead), then restore it: each table is acyclic and current at every step.
    Write(d.engine / "B.arcsyntax", Grammar("B", R"j([".b"])j", "", R"j([{"begin":"\\[","end":"\\]","embed":"C"}])j"));
    reg.Reload();
    CHECK(allFinite());
    Write(d.engine / "B.arcsyntax", Grammar("B", R"j([".b"])j", "", R"j([{"begin":"\\[","end":"\\]","embed":"A"}])j"));
    reg.Reload();
    CHECK(allFinite());
    // The snapshots a worker might still hold from before stay what they were: a1 still reaches only b1.
    CHECK(a1->Embed(0) == b1);
    CHECK(b1->Embed(0) == nullptr);
}

TEST_CASE("GrammarRegistry: Plain Text is MakePlainTextGrammar and the answer for a failed compile or no match", "[text-registry]")
{
    Dirs d;
    Write(d.engine / "Ok.arcsyntax", Grammar("Ok", R"j([".ok"])j"));
    Write(d.engine / "BadRe.arcsyntax", Grammar("BadRe", R"j([".bre"])j", "", R"j([{"match":"[unclosed"}])j"));
    Write(d.engine / "BadFirst.arcsyntax", Grammar("BadFirst", R"j([".bf"])j", R"j("firstLine":"(",)j"));
    Problems p;
    GrammarRegistry reg;
    reg.SetProblemSink(p.Sink());
    reg.SetSearchDirs(d.All());
    reg.Reload();

    const GrammarSnapshot plain = reg.PlainText();
    REQUIRE(plain != nullptr);
    CHECK(plain->Name() == "Plain Text");
    CHECK(plain->Rules().RuleCount() == 0u);   // the built-in: no rules
    CHECK(plain->LineLocal());
    CHECK(reg.Find("Plain Text") == plain);
    CHECK(p.byKey.size() == 2u);               // one Invalid row per broken file

    // A grammar whose compile fails (no earlier grammar of that name to keep) resolves to Plain Text ...
    CHECK(reg.Find("BadRe") == plain);
    CHECK(reg.Find("BadFirst") == plain);
    // ... and so does a file it claims, by extension, by first line, or through the picker's memory.
    CHECK(reg.Detect("x.bre", "", {}) == plain);
    CHECK(reg.Detect("x.bf", "(", {}) == plain);
    const std::vector<LanguageOverride> rememberedBroken{ { ".zzz", "BadRe" } };
    CHECK(reg.Detect("x.zzz", "", rememberedBroken) == plain);
    // No grammar matches: no extension, an unknown extension, an unmatched first line, a remembered name that is gone.
    CHECK(reg.Detect("README", "", {}) == plain);
    CHECK(reg.Detect("x.zzz", "#!/bin/sh", {}) == plain);
    const std::vector<LanguageOverride> rememberedGone{ { ".zzz", "Deleted" } };
    CHECK(reg.Detect("x.zzz", "", rememberedGone) == plain);
    CHECK(reg.Detect("x.ok", "", {})->Name() == "Ok");   // detection itself works
}

TEST_CASE("GrammarRegistry: a broken grammar keeps its files and firstLine claim and resolves to Plain Text", "[text-registry]")
{
    Dirs d;
    // The engine's "Good" claims .zz; the project's "Broken" claims .zz and a shebang, but its pattern fails to compile.
    Write(d.engine / "Good.arcsyntax", Grammar("Good", R"([".zz"])", R"("firstLine":"^#!good",)"));
    Write(d.project / "Broken.arcsyntax",
          Grammar("Broken", R"([".zz"])", R"("firstLine":"^#!broken",)", R"([{"match":"(oops"}])"));
    GrammarRegistry reg;
    reg.SetSearchDirs(d.All());
    reg.Reload();
    REQUIRE(reg.Find("Good") != nullptr);
    REQUIRE(reg.Find("Broken") != nullptr);
    CHECK(reg.Find("Broken")->Name() == "Plain Text");   // broken -> Plain Text snapshot
    // The later (project) entry wins the extension even though it is broken: the breakage is not hidden by Good.
    CHECK(reg.Detect("a.zz", "", {})->Name() == "Plain Text");
    CHECK(reg.Detect("noext", "#!broken", {})->Name() == "Plain Text");
    CHECK(reg.Detect("noext", "#!good", {})->Name() == "Good");
}
