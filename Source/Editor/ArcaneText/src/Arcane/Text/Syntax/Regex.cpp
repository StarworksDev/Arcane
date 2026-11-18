#include <Arcane/Text/Syntax/Regex.hpp>

#include <Arcane/Core/Constant.hpp>

#define PCRE2_STATIC
#define PCRE2_CODE_UNIT_WIDTH 8
#include <pcre2.h>

#include <cassert>

namespace Arcane::Text
{
    namespace
    {
        ARC_CONSTANT("capacity hint: the JIT stack a MatchScratch starts with; PCRE2 grows it on demand up to kJitStackMaxBytes")
        constexpr std::size_t kJitStackStartBytes = 32 * 1024;
        ARC_CONSTANT("memory cap: the most JIT stack one thread's matches may use; exhausting it is a LimitHit, the JIT's analogue of the depth limit PCRE2 ignores under JIT")
        constexpr std::size_t kJitStackMaxBytes = 1024 * 1024;
        ARC_CONSTANT("capacity hint: ovector pairs a fresh MatchScratch allocates; EnsureOvector grows it for patterns with more groups")
        constexpr std::uint32_t kInitialOvectorPairs = 16;

        std::string ErrorText(int code)
        {
            PCRE2_UCHAR buffer[256];
            const int n = pcre2_get_error_message(code, buffer, sizeof buffer);
            if (n < 0) return "PCRE2 error " + std::to_string(code);
            return std::string(reinterpret_cast<const char*>(buffer), static_cast<std::size_t>(n));
        }

        bool IsLimitError(int rc) noexcept
        {
            return rc == PCRE2_ERROR_MATCHLIMIT || rc == PCRE2_ERROR_DEPTHLIMIT || rc == PCRE2_ERROR_HEAPLIMIT
                || rc == PCRE2_ERROR_JIT_STACKLIMIT;
        }

        std::uint32_t BuiltInLimit(std::uint32_t what) noexcept
        {
            std::uint32_t value = 0;
            pcre2_config(what, &value);
            return value;
        }
    }

    Regex::~Regex()
    {
        if (m_code) pcre2_code_free(m_code);
    }

    std::expected<std::shared_ptr<const Regex>, RegexError> Regex::Compile(std::string_view pattern, RegexOptions options)
    {
        std::uint32_t flags = PCRE2_UTF | PCRE2_MATCH_INVALID_UTF;
        if (HasOption(options, RegexOptions::Caseless))  flags |= PCRE2_CASELESS;
        if (HasOption(options, RegexOptions::Multiline)) flags |= PCRE2_MULTILINE;
        if (HasOption(options, RegexOptions::DotAll))    flags |= PCRE2_DOTALL;
        if (HasOption(options, RegexOptions::Ucp))       flags |= PCRE2_UCP;

        int errorCode = 0;
        PCRE2_SIZE errorOffset = 0;
        pcre2_code* code = pcre2_compile(reinterpret_cast<PCRE2_SPTR>(pattern.data()), pattern.size(), flags,
                                         &errorCode, &errorOffset, nullptr);
        if (!code) return std::unexpected(RegexError{ ErrorText(errorCode), static_cast<std::size_t>(errorOffset) });

        std::shared_ptr<Regex> re(new Regex());
        re->m_code = code;
        re->m_pattern = std::string(pattern);
        pcre2_pattern_info(code, PCRE2_INFO_CAPTURECOUNT, &re->m_captureCount);
        pcre2_pattern_info(code, PCRE2_INFO_MINLENGTH, &re->m_minLength);
        re->m_usesStartAnchor = pattern.find("\\G") != std::string_view::npos;
        if (!HasOption(options, RegexOptions::NoJit))
            re->m_jitted = pcre2_jit_compile(code, PCRE2_JIT_COMPLETE) == 0;   // a JIT failure falls back to the interpreter
        return std::shared_ptr<const Regex>(std::move(re));
    }

    MatchScratch::MatchScratch(RegexLimits limits)
        : m_limits(limits)
    {
        m_matchData = pcre2_match_data_create(kInitialOvectorPairs, nullptr);
        m_ovecPairs = m_matchData ? kInitialOvectorPairs : 0;
        m_context = pcre2_match_context_create(nullptr);
        m_jitStack = pcre2_jit_stack_create(kJitStackStartBytes, kJitStackMaxBytes, nullptr);
        if (m_context) pcre2_jit_stack_assign(m_context, nullptr, m_jitStack);
        ApplyLimits();
    }

    MatchScratch::~MatchScratch()
    {
        pcre2_match_data_free(m_matchData);
        pcre2_match_context_free(m_context);
        pcre2_jit_stack_free(m_jitStack);
    }

    void MatchScratch::SetLimits(RegexLimits limits)
    {
        m_limits = limits;
        ApplyLimits();
    }

    void MatchScratch::ApplyLimits()
    {
        if (!m_context) return;
        pcre2_set_match_limit(m_context, m_limits.matchLimit ? m_limits.matchLimit : BuiltInLimit(PCRE2_CONFIG_MATCHLIMIT));
        pcre2_set_depth_limit(m_context, m_limits.depthLimit ? m_limits.depthLimit : BuiltInLimit(PCRE2_CONFIG_DEPTHLIMIT));
    }

    void MatchScratch::EnsureOvector(std::uint32_t pairs)
    {
        if (pairs <= m_ovecPairs) return;
        pcre2_match_data* grown = pcre2_match_data_create(pairs, nullptr);
        if (!grown) return;   // allocation failed: keep the old data and its pair count
        pcre2_match_data_free(m_matchData);
        m_matchData = grown;
        m_ovecPairs = pairs;
    }

    void MatchScratch::CheckThread()
    {
        if (m_owner == std::thread::id{}) m_owner = std::this_thread::get_id();
        assert(m_owner == std::this_thread::get_id() && "a MatchScratch belongs to one thread (spec s4.2)");
    }

    MatchStatus MatchScratch::Match(const Regex& re, std::string_view subject, std::size_t start, MatchFlags flags)
    {
        CheckThread();
        m_lastSlots = 0;
        if (start > subject.size())
        {
            m_lastError = PCRE2_ERROR_NOMATCH;
            return MatchStatus::NoMatch;
        }
        EnsureOvector(re.CaptureCount() + 1);
        if (!m_context || !m_matchData || m_ovecPairs < re.CaptureCount() + 1)
        {
            m_lastError = PCRE2_ERROR_NOMEMORY;
            return MatchStatus::Error;
        }
        std::uint32_t options = 0;
        if (HasFlag(flags, MatchFlags::NotEmpty))        options |= PCRE2_NOTEMPTY;
        if (HasFlag(flags, MatchFlags::NotEmptyAtStart)) options |= PCRE2_NOTEMPTY_ATSTART;
        if (HasFlag(flags, MatchFlags::NotBol))          options |= PCRE2_NOTBOL;
        if (HasFlag(flags, MatchFlags::NotEol))          options |= PCRE2_NOTEOL;
        // The JIT compiles PCRE2_JIT_COMPLETE only, so for a PARTIAL_HARD call pcre2_match's
        // jit_check_exec finds no partial-hard code and skips the JIT; the interpreter runs it (same
        // match/depth limits). PCRE2_ANCHORED is not a JIT match-time option: also the interpreter.
        if (HasFlag(flags, MatchFlags::PartialHard))     options |= PCRE2_PARTIAL_HARD;
        if (HasFlag(flags, MatchFlags::Anchored))        options |= PCRE2_ANCHORED;
        const int rc = pcre2_match(re.Code(), reinterpret_cast<PCRE2_SPTR>(subject.data()), subject.size(), start,
                                   options, m_matchData, m_context);
        if (rc > 0)
        {
            m_lastError = 0;
            m_lastSlots = static_cast<std::uint32_t>(rc);   // highest group that matched, + 1
            return MatchStatus::Match;
        }
        if (rc == PCRE2_ERROR_PARTIAL)
        {
            m_lastError = rc;
            m_lastSlots = 1;   // ovector[0] = the partial match's start, ovector[1] = the subject's end
            return MatchStatus::Partial;
        }
        m_lastError = rc;
        if (rc == PCRE2_ERROR_NOMATCH) return MatchStatus::NoMatch;
        if (IsLimitError(rc))
        {
            ++m_limitHits;
            return MatchStatus::LimitHit;
        }
        return MatchStatus::Error;   // rc == 0 cannot happen: EnsureOvector sized the vector for every group
    }

    std::uint32_t Regex::MaxLookbehind() const noexcept
    {
        std::uint32_t n = 0;
        pcre2_pattern_info(m_code, PCRE2_INFO_MAXLOOKBEHIND, &n);
        return n;
    }

    bool MatchScratch::Group(std::uint32_t i, std::size_t& begin, std::size_t& end) const noexcept
    {
        if (i >= m_lastSlots) return false;
        const PCRE2_SIZE* ov = pcre2_get_ovector_pointer(m_matchData);
        if (ov[2 * i] == PCRE2_UNSET) return false;
        begin = static_cast<std::size_t>(ov[2 * i]);
        end   = static_cast<std::size_t>(ov[2 * i + 1]);
        return true;
    }

    std::string MatchScratch::LastErrorMessage() const
    {
        return m_lastError == 0 ? std::string() : ErrorText(m_lastError);
    }
}
