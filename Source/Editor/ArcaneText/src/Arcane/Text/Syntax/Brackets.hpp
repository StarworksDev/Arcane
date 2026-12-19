#pragma once

// Bracket pairs from the grammar (spec s4.6), skipping brackets in string.*
// and comment.* scopes. Pure; reads tokens only through TokenLookup.
//
// The long-line cap (s3.5): bytes at/past `maxLineBytes` on a longer line
// have no known scope (the tokenizer leaves them one scope-0 run), so they
// are never brackets and no match or enclosing pair is reported across them.
// Pass the same cap the tokens were made under (editor.text.longLineMaxBytes).

#include <Arcane/Modules/ArcaneTextApi.hpp>
#include <Arcane/Text/Core/Rope.hpp>
#include <Arcane/Text/Syntax/Grammar.hpp>
#include <Arcane/Text/Syntax/SyntaxTypes.hpp>

#include <cstdint>
#include <functional>
#include <optional>

namespace Arcane::Text
{
    using TokenLookup = std::function<const LineTokens*(std::uint32_t row)>;

    struct BracketPair
    {
        ByteOffset open = 0;
        ByteOffset close = 0;
        bool operator==(const BracketPair&) const = default;
    };

    // True when byte `col` of a line with `tokens` is code (not string or
    // comment). nullptr tokens = not highlighted yet = code.
    [[nodiscard]] ARC_TEXT_API bool IsCodeAt(const LineTokens* tokens, std::uint32_t col) noexcept;

    // `at` is a bracket's offset; returns its partner's offset.
    [[nodiscard]] ARC_TEXT_API std::optional<ByteOffset> FindMatchingBracket(const Rope& text, ByteOffset at, const GrammarRules& grammar,
                                                                const TokenLookup& tokens, std::uint32_t maxLines,
                                                                std::uint32_t maxLineBytes);
    // The innermost pair whose open is before `cursor` and close at or after it.
    [[nodiscard]] ARC_TEXT_API std::optional<BracketPair> FindEnclosingBrackets(const Rope& text, ByteOffset cursor, const GrammarRules& grammar,
                                                                   const TokenLookup& tokens, std::uint32_t maxLines,
                                                                   std::uint32_t maxLineBytes);
}
