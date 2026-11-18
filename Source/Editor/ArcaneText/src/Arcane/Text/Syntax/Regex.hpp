#pragma once

// The one regex engine of the text editor (spec s4.2): PCRE2 10.49, 8-bit,
// JIT. A Regex is compiled once and shared READ-ONLY across threads (grammar
// snapshots, compiled find queries). Everything PCRE2 mutates while matching
// -- match data, the match context with its limits, the JIT stack -- lives in
// a MatchScratch, and each thread owns its own (the UI thread one, the
// highlight worker one). Every pattern is compiled with PCRE2_UTF |
// PCRE2_MATCH_INVALID_UTF, so raw invalid bytes (spec s3.5) never make a
// match fail; they simply never match '.' or a class.

#include <Arcane/Modules/ArcaneTextApi.hpp>

#include <cstddef>
#include <cstdint>
#include <expected>
#include <memory>
#include <string>
#include <string_view>
#include <thread>

struct pcre2_real_code_8;
struct pcre2_real_match_data_8;
struct pcre2_real_match_context_8;
struct pcre2_real_jit_stack_8;

namespace Arcane::Text
{
    // editor.text.regexMatchLimit / regexDepthLimit (TE3-3). 0 = PCRE2's
    // built-in default. PCRE2 ignores the depth limit for JIT-compiled
    // patterns; JIT recursion is bounded by the scratch's JIT stack instead.
    struct RegexLimits
    {
        std::uint32_t matchLimit = 0;
        std::uint32_t depthLimit = 0;
    };

    enum class RegexOptions : std::uint32_t
    {
        None      = 0,
        Caseless  = 1u << 0,
        Multiline = 1u << 1,   // ^ and $ at internal newlines (the multi-line search path, s4.2)
        DotAll    = 1u << 2,
        Ucp       = 1u << 3,   // Unicode \w \d \s \b (grammars always; find/vim decide per query)
        NoJit     = 1u << 4,   // interpreter only (tests and the depth-limit measurement)
    };
    [[nodiscard]] constexpr RegexOptions operator|(RegexOptions a, RegexOptions b) noexcept
    {
        return static_cast<RegexOptions>(static_cast<std::uint32_t>(a) | static_cast<std::uint32_t>(b));
    }
    [[nodiscard]] constexpr bool HasOption(RegexOptions set, RegexOptions bit) noexcept
    {
        return (static_cast<std::uint32_t>(set) & static_cast<std::uint32_t>(bit)) != 0;
    }

    struct RegexError
    {
        std::string message;
        std::size_t offset = 0;   // byte offset into the pattern
    };

    class ARC_TEXT_API Regex
    {
    public:
        ~Regex();
        Regex(const Regex&)            = delete;
        Regex& operator=(const Regex&) = delete;

        [[nodiscard]] static std::expected<std::shared_ptr<const Regex>, RegexError>
        Compile(std::string_view pattern, RegexOptions options = RegexOptions::None);

        [[nodiscard]] const std::string& Pattern() const noexcept { return m_pattern; }
        [[nodiscard]] std::uint32_t CaptureCount() const noexcept { return m_captureCount; }
        [[nodiscard]] std::uint32_t MinLength() const noexcept { return m_minLength; }
        [[nodiscard]] bool Jitted() const noexcept { return m_jitted; }
        // The pattern text contains \G, so its result depends on the start
        // offset: the tokenizer never reuses a cached match for it (TE3-9).
        [[nodiscard]] bool UsesStartAnchor() const noexcept { return m_usesStartAnchor; }
        [[nodiscard]] const pcre2_real_code_8* Code() const noexcept { return m_code; }
        // The longest lookbehind in CHARACTERS (PCRE2_INFO_MAXLOOKBEHIND); a UTF-8 window needs 4x that in bytes.
        [[nodiscard]] std::uint32_t MaxLookbehind() const noexcept;

    private:
        Regex() = default;

        pcre2_real_code_8* m_code = nullptr;
        std::string        m_pattern;
        std::uint32_t      m_captureCount = 0;
        std::uint32_t      m_minLength = 0;
        bool               m_jitted = false;
        bool               m_usesStartAnchor = false;
    };

    enum class MatchStatus : std::uint8_t { Match, NoMatch, LimitHit, Error, Partial };

    enum class MatchFlags : std::uint32_t
    {
        None            = 0,
        NotEmpty        = 1u << 0,   // PCRE2_NOTEMPTY: an empty match never counts
        NotEmptyAtStart = 1u << 1,   // PCRE2_NOTEMPTY_ATSTART: no empty match AT the start offset
        NotBol          = 1u << 2,   // PCRE2_NOTBOL: the subject's start is not a line start (a long line's later window)
        NotEol          = 1u << 3,   // PCRE2_NOTEOL: the subject's end is not a line end (a long line's earlier window)
        PartialHard     = 1u << 4,   // PCRE2_PARTIAL_HARD: a match that runs into the subject's end is Partial, never cut
        Anchored        = 1u << 5,   // PCRE2_ANCHORED: the match must start AT the start offset (interpreter only)
    };
    [[nodiscard]] constexpr MatchFlags operator|(MatchFlags a, MatchFlags b) noexcept
    {
        return static_cast<MatchFlags>(static_cast<std::uint32_t>(a) | static_cast<std::uint32_t>(b));
    }
    [[nodiscard]] constexpr bool HasFlag(MatchFlags set, MatchFlags bit) noexcept
    {
        return (static_cast<std::uint32_t>(set) & static_cast<std::uint32_t>(bit)) != 0;
    }

    class ARC_TEXT_API MatchScratch
    {
    public:
        explicit MatchScratch(RegexLimits limits);
        ~MatchScratch();
        MatchScratch(const MatchScratch&)            = delete;
        MatchScratch& operator=(const MatchScratch&) = delete;

        void SetLimits(RegexLimits limits);
        [[nodiscard]] RegexLimits Limits() const noexcept { return m_limits; }

        // Searches `subject` from byte `start` (lookbehind may look before
        // it). A start past the end is a NoMatch. LimitHit = match limit,
        // depth limit, heap limit or JIT stack exhausted.
        MatchStatus Match(const Regex& re, std::string_view subject, std::size_t start, MatchFlags flags = MatchFlags::None);

        // Group i of the last Match; false when it did not participate or i
        // is out of range. Group 0 is the whole match.
        [[nodiscard]] bool Group(std::uint32_t i, std::size_t& begin, std::size_t& end) const noexcept;
        [[nodiscard]] std::uint32_t GroupSlots() const noexcept { return m_lastSlots; }

        [[nodiscard]] int LastErrorCode() const noexcept { return m_lastError; }
        [[nodiscard]] std::string LastErrorMessage() const;
        [[nodiscard]] std::uint64_t LimitHits() const noexcept { return m_limitHits; }

    private:
        void EnsureOvector(std::uint32_t pairs);
        void ApplyLimits();
        void CheckThread();

        pcre2_real_match_data_8*    m_matchData = nullptr;
        pcre2_real_match_context_8* m_context = nullptr;
        pcre2_real_jit_stack_8*     m_jitStack = nullptr;
        std::uint32_t               m_ovecPairs = 0;
        std::uint32_t               m_lastSlots = 0;
        RegexLimits                 m_limits;
        int                         m_lastError = 0;
        std::uint64_t               m_limitHits = 0;
        std::thread::id             m_owner;   // the first thread that matched; asserted after (s4.2: one scratch per thread)
    };
}
