#pragma once

// Cursor-marker cases for TextCommands tables (text-editor spec s11.1):
//   '|'  a cursor, or a selection's head
//   '^'  a selection's anchor BEFORE its head: "a^bc|d" selects "bc", head last
//   '~'  a selection's anchor AFTER its head:  "a|bc~d" selects "bc", reversed
// Ids follow text order, so the LAST selection written is the primary. Case
// texts never contain '|', '^' or '~' themselves.

#include <catch2/catch_test_macros.hpp>

#include <Arcane/Text/Core/TextCommands.hpp>
#include <Arcane/Text/Core/Utf8.hpp>

#include <algorithm>
#include <cstdint>
#include <initializer_list>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace Arcane::Text::Test
{
    inline std::string S(std::initializer_list<char32_t> cps)
    {
        std::string out;
        for (const char32_t cp : cps) Utf8::Append(out, cp);
        return out;
    }

    struct Marked
    {
        std::string text;
        std::vector<Selection> sels;
    };

    inline Marked ParseMarked(std::string_view s)
    {
        Marked m;
        std::optional<ByteOffset> openAnchor;   // a '^' waiting for its '|'
        std::optional<std::size_t> lastCursor;  // a '|' a following '~' may turn into a reversed selection
        std::uint32_t id = 1;
        for (const char c : s)
        {
            const ByteOffset at = m.text.size();
            if (c == '^')
            {
                openAnchor = at;
                lastCursor.reset();
                continue;
            }
            if (c == '|')
            {
                const bool cursor = !openAnchor.has_value();
                m.sels.push_back({ id++, openAnchor.value_or(at), at, std::nullopt });
                openAnchor.reset();
                lastCursor = cursor ? std::optional<std::size_t>(m.sels.size() - 1) : std::nullopt;
                continue;
            }
            if (c == '~')
            {
                REQUIRE(lastCursor.has_value());
                m.sels[*lastCursor].anchor = at;
                lastCursor.reset();
                continue;
            }
            m.text.push_back(c);
        }
        REQUIRE_FALSE(openAnchor.has_value());
        return m;
    }

    inline std::string FormatMarked(std::string_view text, std::span<const Selection> sels)
    {
        std::vector<std::pair<ByteOffset, char>> marks;
        for (const Selection& s : sels)
        {
            if (s.Empty())
            {
                marks.push_back({ s.head, '|' });
            }
            else if (!s.Reversed())
            {
                marks.push_back({ s.anchor, '^' });
                marks.push_back({ s.head, '|' });
            }
            else
            {
                marks.push_back({ s.head, '|' });
                marks.push_back({ s.anchor, '~' });
            }
        }
        std::stable_sort(marks.begin(), marks.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
        std::string out;
        std::size_t at = 0;
        for (const auto& [pos, ch] : marks)
        {
            out.append(text.substr(at, static_cast<std::size_t>(pos) - at));
            out.push_back(ch);
            at = static_cast<std::size_t>(pos);
        }
        out.append(text.substr(at));
        return out;
    }

    // A buffer + selections + commands built from a marked string. The rope uses
    // 8-byte leaves so commands cross chunk seams; the clock is fixed so every
    // typing step falls inside the undo grouping window.
    class Doc
    {
    public:
        explicit Doc(std::string_view marked, EditContext ctx = {}) : Doc(ParseMarked(marked), std::move(ctx)) {}
        Doc(const Doc&) = delete;
        Doc& operator=(const Doc&) = delete;

        TextCommands& Cmd() noexcept { return m_cmds; }
        TextBuffer& Buffer() noexcept { return m_buffer; }
        SelectionSet& Sels() noexcept { return m_sels; }
        [[nodiscard]] std::string Show() const { return FormatMarked(m_buffer.Text().ToString(), m_sels.All()); }

    private:
        Doc(Marked m, EditContext ctx)
            : m_buffer(Rope::FromUtf8(m.text, 8), EolMap{}), m_sels(std::move(m.sels)), m_cmds(m_buffer, m_sels, std::move(ctx))
        {
            m_buffer.SetClock([] { return std::uint64_t(0); });
        }

        TextBuffer m_buffer;
        SelectionSet m_sels;
        TextCommands m_cmds;
    };

    struct Case
    {
        std::string before;
        std::string after;
    };

    template <class F>
    void CheckCases(std::initializer_list<Case> cases, F&& command, const EditContext& ctx = {})
    {
        for (const Case& c : cases)
        {
            INFO("before: " << c.before);
            Doc d(c.before, ctx);
            command(d.Cmd());
            CHECK(d.Show() == c.after);
        }
    }
}
