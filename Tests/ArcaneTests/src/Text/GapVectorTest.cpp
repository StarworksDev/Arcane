#include <catch2/catch_test_macros.hpp>
#include <rapidcheck.h>
#include <rapidcheck/catch.h>

#include <Arcane/Text/Syntax/GapVector.hpp>

#include <vector>

using Arcane::Text::GapVector;

TEST_CASE("GapVector: assign, replace in the middle, at the ends, and index", "[text-highlight]")
{
    GapVector<int> v;
    v.Assign(5);
    CHECK(v.size() == 5u);
    for (int i = 0; i < 5; ++i) v[static_cast<std::size_t>(i)] = i;
    v.Replace(2, 1, 3);   // 0 1 _ _ _ 3 4
    REQUIRE(v.size() == 7u);
    CHECK(v[0] == 0); CHECK(v[1] == 1); CHECK(v[2] == 0); CHECK(v[4] == 0); CHECK(v[5] == 3); CHECK(v[6] == 4);
    v.Replace(7, 0, 2);   // append
    CHECK(v.size() == 9u);
    v.Replace(0, 2, 0);   // erase the front
    CHECK(v.size() == 7u);
    CHECK(v[3] == 3);
}

TEST_CASE("GapVector: random replaces equal a std::vector model", "[text-highlight][property]")
{
    rc::prop("model", [] {
        GapVector<int> v;
        std::vector<int> model;
        int next = 1;
        const int ops = *rc::gen::inRange(1, 60);
        for (int i = 0; i < ops; ++i)
        {
            const std::size_t at = *rc::gen::inRange<std::size_t>(0, model.size() + 1);
            const std::size_t erase = *rc::gen::inRange<std::size_t>(0, model.size() - at + 1);
            const std::size_t insert = *rc::gen::inRange<std::size_t>(0, 40);
            v.Replace(at, erase, insert);
            model.erase(model.begin() + static_cast<std::ptrdiff_t>(at), model.begin() + static_cast<std::ptrdiff_t>(at + erase));
            model.insert(model.begin() + static_cast<std::ptrdiff_t>(at), insert, 0);
            for (std::size_t k = 0; k < insert; ++k)
            {
                v[at + k] = next;
                model[at + k] = next;
                ++next;
            }
            RC_ASSERT(v.size() == model.size());
            for (std::size_t k = 0; k < model.size(); ++k) RC_ASSERT(v[k] == model[k]);
        }
    });
}
