#include <catch2/catch_test_macros.hpp>
#include <rapidcheck.h>
#include <rapidcheck/catch.h>

#include <Arcane/Text/Syntax/GapVector.hpp>

#include <string>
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
                RC_ASSERT(v[at + k] == 0);   // an inserted slot is T{} until written
                v[at + k] = next;
                model[at + k] = next;
                ++next;
            }
            RC_ASSERT(v.size() == model.size());
            for (std::size_t k = 0; k < model.size(); ++k) RC_ASSERT(v[k] == model[k]);
        }
    });
}

// A non-trivial T exposes self-move bugs that int hides: a Replace while the gap is empty (the first one after
// Assign, and any that exactly fills the gap) must not move elements onto themselves.
TEST_CASE("GapVector: non-trivial T survives replaces with an empty gap", "[text-highlight]")
{
    const auto fill = [](GapVector<std::string>& v, std::size_t n) {
        v.Assign(n);
        for (std::size_t i = 0; i < n; ++i) v[i] = "row-" + std::to_string(i) + "-with-a-long-enough-payload-to-leave-sso";
    };
    const auto payload = [](std::size_t i) { return "row-" + std::to_string(i) + "-with-a-long-enough-payload-to-leave-sso"; };

    SECTION("at the front")
    {
        GapVector<std::string> v;
        fill(v, 6);
        v.Replace(0, 2, 1);   // erase rows 0,1; one new slot
        REQUIRE(v.size() == 5u);
        CHECK(v[0].empty());
        for (std::size_t i = 1; i < 5; ++i) CHECK(v[i] == payload(i + 1));
    }
    SECTION("in the middle")
    {
        GapVector<std::string> v;
        fill(v, 6);
        v.Replace(3, 1, 2);   // erase row 3; two new slots
        REQUIRE(v.size() == 7u);
        for (std::size_t i = 0; i < 3; ++i) CHECK(v[i] == payload(i));
        CHECK(v[3].empty());
        CHECK(v[4].empty());
        CHECK(v[5] == payload(4));
        CHECK(v[6] == payload(5));
    }
    SECTION("at the end")
    {
        GapVector<std::string> v;
        fill(v, 4);
        v.Replace(4, 0, 2);
        REQUIRE(v.size() == 6u);
        for (std::size_t i = 0; i < 4; ++i) CHECK(v[i] == payload(i));
        CHECK(v[4].empty());
        CHECK(v[5].empty());
    }
    SECTION("rows of vectors, repeated replaces")
    {
        GapVector<std::vector<int>> v;
        v.Assign(5);
        for (std::size_t i = 0; i < 5; ++i) v[i] = std::vector<int>(3, static_cast<int>(i) + 1);
        v.Replace(2, 0, 0);   // gap empty, moves nothing
        v.Replace(4, 1, 0);
        v.Replace(0, 1, 0);
        REQUIRE(v.size() == 3u);
        CHECK(v[0] == std::vector<int>(3, 2));
        CHECK(v[1] == std::vector<int>(3, 3));
        CHECK(v[2] == std::vector<int>(3, 4));
    }
}
