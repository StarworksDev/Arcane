#include <catch2/catch_test_macros.hpp>

#include <Arcane/Text/Syntax/StateTable.hpp>

#include <thread>
#include <vector>

using namespace Arcane::Text;

TEST_CASE("StateTable: equal stacks share an id; the empty stack is kRoot", "[text-tokenizer]")
{
    StateTable t;
    const auto* g = reinterpret_cast<const CompiledGrammar*>(0x1000);   // identity only; never dereferenced
    const auto* h = reinterpret_cast<const CompiledGrammar*>(0x2000);
    CHECK(t.Intern({}) == StateTable::kRoot);
    const std::vector<StateFrame> a{ { g, 3 } }, b{ { g, 3 }, { h, 1 } }, c{ { h, 3 } };
    const StateId ia = t.Intern(a), ib = t.Intern(b), ic = t.Intern(c);
    CHECK(ia != StateTable::kRoot);
    CHECK(ia != ib);
    CHECK(ia != ic);   // same rule index, different grammar
    CHECK(t.Intern(std::vector<StateFrame>{ { g, 3 } }) == ia);
    CHECK(t.Frames(ib) == b);
    CHECK(t.Frames(StateTable::kRoot).empty());
    CHECK(t.Size() == 4u);
    CHECK(kNoState != StateTable::kRoot);
}

TEST_CASE("StateTable: two threads interning the same stacks agree", "[text-tokenizer]")
{
    StateTable t;
    const auto* g = reinterpret_cast<const CompiledGrammar*>(0x1000);
    std::vector<StateId> x(300), y(300);
    auto work = [&](std::vector<StateId>& out) {
        for (std::size_t i = 0; i < out.size(); ++i)
        {
            std::vector<StateFrame> s(1 + i % 5, StateFrame{ g, static_cast<std::uint32_t>(i % 7) });
            out[i] = t.Intern(s);
        }
    };
    std::thread a(work, std::ref(x)), b(work, std::ref(y));
    a.join(); b.join();
    CHECK(x == y);
}
