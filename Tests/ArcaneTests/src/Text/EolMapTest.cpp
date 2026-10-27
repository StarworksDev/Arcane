// EolMap (text-editor spec s3.5): exceptions shift like anchors, new breaks
// take the dominant style, and Restore after the inverse edit gives back the
// exact map (what undo relies on for byte-identical saves).

#include <catch2/catch_test_macros.hpp>
#include <rapidcheck.h>
#include <rapidcheck/catch.h>

#include <Arcane/Text/Core/EolMap.hpp>

#include <vector>

using namespace Arcane::Text;

TEST_CASE("EolMap: dominant style, exceptions and SetStyle", "[text-eol]")
{
    EolMap m(Eol::CRLF);
    CHECK(m.StyleOf(0) == Eol::CRLF);
    m.SetStyle(2, Eol::LF);
    m.SetStyle(5, Eol::CR);
    CHECK(m.IsMixed());
    CHECK(m.StyleOf(2) == Eol::LF);
    CHECK(m.StyleOf(5) == Eol::CR);
    CHECK(m.StyleOf(3) == Eol::CRLF);
    m.SetStyle(2, Eol::CRLF);   // back to dominant: the exception goes away
    REQUIRE(m.Exceptions().size() == 1u);
    CHECK(m.Exceptions()[0] == EolException{ 5, Eol::CR });
    CHECK(EolMap::Bytes(Eol::LF) == "\n");
    CHECK(EolMap::Bytes(Eol::CRLF) == "\r\n");
    CHECK(EolMap::Bytes(Eol::CR) == "\r");
}

TEST_CASE("EolMap: an edit deletes its breaks' exceptions and shifts the rest", "[text-eol]")
{
    EolMap m(Eol::LF);
    m.SetStyle(1, Eol::CRLF);
    m.SetStyle(2, Eol::CR);
    m.SetStyle(4, Eol::CRLF);
    // Join rows 1..3: the edit starts on row 1 and removes the breaks of rows 1 and 2.
    const std::vector<EolException> gone = m.ApplyEdit(1, 2, 0);
    CHECK(gone == std::vector<EolException>{ { 1, Eol::CRLF }, { 2, Eol::CR } });
    CHECK(m.StyleOf(2) == Eol::CRLF);   // the old row-4 break, now row 2
    CHECK(m.StyleOf(1) == Eol::LF);
    // The inverse edit puts two dominant breaks back; Restore re-applies the styles.
    m.ApplyEdit(1, 0, 2);
    m.Restore(gone);
    CHECK(m.StyleOf(1) == Eol::CRLF);
    CHECK(m.StyleOf(2) == Eol::CR);
    CHECK(m.StyleOf(4) == Eol::CRLF);
}

TEST_CASE("EolMap: random edits match a per-break model, and undo restores the map exactly", "[text-eol]")
{
    rc::prop("StyleOf == model after every ApplyEdit; inverse + Restore == before", [] {
        const auto pick = [] { return static_cast<Eol>(*rc::gen::inRange(0, 3)); };
        const Eol dominant = pick();
        EolMap map(dominant);
        std::vector<Eol> model(*rc::gen::inRange<std::size_t>(0, 30));
        for (std::size_t i = 0; i < model.size(); ++i)
        {
            model[i] = pick();
            map.SetStyle(static_cast<std::uint32_t>(i), model[i]);
        }
        const int steps = *rc::gen::inRange(1, 20);
        for (int s = 0; s < steps; ++s)
        {
            const auto first = *rc::gen::inRange<std::uint32_t>(0, static_cast<std::uint32_t>(model.size()) + 1);
            const auto removed = *rc::gen::inRange<std::uint32_t>(0, static_cast<std::uint32_t>(model.size()) - first + 1);
            const auto inserted = *rc::gen::inRange<std::uint32_t>(0, 4);
            const EolMap before = map;
            const std::vector<Eol> modelBefore = model;
            const std::vector<EolException> gone = map.ApplyEdit(first, removed, inserted);
            model.erase(model.begin() + first, model.begin() + first + removed);
            model.insert(model.begin() + first, inserted, dominant);
            for (std::uint32_t r = 0; r < model.size() + 2; ++r)
                RC_ASSERT(map.StyleOf(r) == (r < model.size() ? model[r] : dominant));
            if (*rc::gen::inRange(0, 3) == 0)   // undo this step
            {
                map.ApplyEdit(first, inserted, removed);
                map.Restore(gone);
                RC_ASSERT(map == before);
                model = modelBefore;
            }
        }
    });
}

TEST_CASE("EolMap: AppendRows carries a decoded tail's styles", "[text-eol]")
{
    EolMap m(Eol::CRLF);
    EolMap tail(Eol::LF);
    tail.SetStyle(1, Eol::CRLF);   // the tail's breaks: LF, CRLF, LF
    m.AppendRows(10, tail, 3);
    CHECK(m.StyleOf(10) == Eol::LF);
    CHECK(m.StyleOf(11) == Eol::CRLF);
    CHECK(m.StyleOf(12) == Eol::LF);
    CHECK(m.StyleOf(9) == Eol::CRLF);
}
