#include <catch2/catch_test_macros.hpp>

#include <Arcane/Text/Syntax/Scope.hpp>

#include <functional>
#include <string>
#include <thread>
#include <vector>

using namespace Arcane::Text;

TEST_CASE("ScopeTable: interning is idempotent; id 0 is the empty scope", "[text-scope]")
{
    ScopeTable t;
    CHECK(t.Size() == 1u);
    CHECK(t.Name(0).empty());
    const ScopeId a = t.Intern("string.quoted.double.json");
    const ScopeId b = t.Intern("comment.line.json");
    CHECK(a != 0u);
    CHECK(a != b);
    CHECK(t.Intern("string.quoted.double.json") == a);
    CHECK(t.Name(a) == "string.quoted.double.json");
    CHECK(t.Find("comment.line.json") == b);
    CHECK_FALSE(t.Find("keyword").has_value());
    CHECK(t.Intern("") == 0u);
}

TEST_CASE("ScopeTable: run flags mark string.* and comment.* by their first segment, and keys as strings", "[text-scope]")
{
    CHECK(RunFlagsForScopeName("string") == kRunString);
    CHECK(RunFlagsForScopeName("string.quoted.double.json") == kRunString);
    CHECK(RunFlagsForScopeName("comment.block.hlsl") == kRunComment);
    CHECK(RunFlagsForScopeName("stringy.thing") == kRunNone);
    CHECK(RunFlagsForScopeName("markup.raw.inline.markdown") == kRunNone);
    // A key's text is literal, never code: JSON's {"a}":1} must not close the object at the key's '}' (finding 3.11).
    CHECK(RunFlagsForScopeName("entity.name.key") == kRunString);
    CHECK(RunFlagsForScopeName("entity.name.key.json") == kRunString);
    CHECK(RunFlagsForScopeName("entity.name.keyword.x") == kRunNone);   // dotted prefix, not a text prefix
    CHECK(RunFlagsForScopeName("entity.name.function.lua") == kRunNone);
    ScopeTable t;
    CHECK(t.Flags(t.Intern("comment.line.ini")) == kRunComment);
    CHECK(t.Flags(0) == kRunNone);
}

TEST_CASE("ScopeTable: concurrent interning agrees on ids", "[text-scope]")
{
    ScopeTable t;
    std::vector<ScopeId> a(200), b(200);
    auto work = [&t](std::vector<ScopeId>& out) {
        for (std::size_t i = 0; i < out.size(); ++i) out[i] = t.Intern("scope.n" + std::to_string(i % 50));
    };
    std::thread t0(work, std::ref(a)), t1(work, std::ref(b));
    t0.join(); t1.join();
    CHECK(a == b);
    CHECK(t.Size() == 51u);
}

TEST_CASE("ScopeMap: longest dotted prefix wins; no partial-segment matches", "[text-scope]")
{
    ScopeTable t;
    const ScopeId dq = t.Intern("string.quoted.double.json");
    const ScopeId sq = t.Intern("string.unquoted.yaml");
    const ScopeId stringy = t.Intern("stringy.value");
    const ScopeId cmt = t.Intern("comment.block.json");
    const ScopeStyle red   { PackRgba(255, 0, 0, 255), true, false, false };
    const ScopeStyle green { PackRgba(0, 255, 0, 255), true, false, true };
    const ScopeStyle grey  { PackRgba(128, 128, 128, 255), true, true, false };
    ScopeMap map(t, { { "string", red }, { "string.quoted", green }, { "comment", grey } });
    CHECK(map.RuleCount() == 3u);
    CHECK(map.Style(dq) == green);
    CHECK(map.Style(sq) == red);
    CHECK_FALSE(map.Style(stringy).hasColor);   // "stringy" is not under "string"
    CHECK(map.Style(cmt) == grey);
    CHECK_FALSE(map.Style(0).hasColor);
}

TEST_CASE("ScopeMap: a scope interned after the map was built resolves lazily", "[text-scope]")
{
    ScopeTable t;
    ScopeMap map(t, { { "keyword.control", { PackRgba(1, 2, 3, 255), true, false, false } } });
    const ScopeId late = t.Intern("keyword.control.lua");
    CHECK(map.Style(late).color == PackRgba(1, 2, 3, 255));
    CHECK(PackRgba(0x11, 0x22, 0x33, 0x44) == 0x44332211u);   // IM_COL32 layout: R in the low byte
}

TEST_CASE("ScopeMap: an id beyond the table resolves to the default and leaves the table alone", "[text-scope]")
{
    ScopeTable t;
    ScopeMap map(t, { { "keyword", { PackRgba(1, 2, 3, 255), true, false, false } } });
    const ScopeId kw = t.Intern("keyword");
    const ScopeStyle held = map.Style(kw);
    CHECK_FALSE(map.Style(0xFFFFFFFFu).hasColor);   // would have been a ~4G-entry resize
    CHECK_FALSE(map.Style(static_cast<ScopeId>(t.Size() + 10)).hasColor);
    CHECK(map.Style(kw) == held);
}
