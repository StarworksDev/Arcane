#pragma once

// Line endings (spec s3.5). The rope stores '\n' only; EolMap records what each
// line break was in the file: a dominant style plus sparse exception rows (CRLF
// in an LF file, LF in a CRLF file, lone CR). Row r's entry describes the break
// that ENDS row r (the r-th '\n'). Edits shift the exceptions like anchors, and
// new breaks take the dominant style. So an unedited file saves back
// byte-identical, and an edit changes only the lines it touched. Converting is
// explicit (TextBuffer::ConvertLineEndings, one undo step); nothing normalises
// silently.

#include <Arcane/Modules/ArcaneTextApi.hpp>

#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>
#include <vector>

namespace Arcane::Text
{
    enum class Eol : std::uint8_t { LF, CRLF, CR };

    struct EolException
    {
        std::uint32_t row = 0;
        Eol eol = Eol::LF;

        friend constexpr bool operator==(const EolException&, const EolException&) = default;
    };

    class ARC_TEXT_API EolMap
    {
    public:
        EolMap() = default;
        explicit EolMap(Eol dominant) : m_dominant(dominant) {}

        [[nodiscard]] Eol Dominant() const noexcept { return m_dominant; }
        [[nodiscard]] Eol StyleOf(std::uint32_t row) const noexcept;
        [[nodiscard]] std::span<const EolException> Exceptions() const noexcept { return m_exceptions; }
        [[nodiscard]] bool IsMixed() const noexcept { return !m_exceptions.empty(); }

        void SetStyle(std::uint32_t row, Eol eol);   // an exception, or none when eol == Dominant()

        // An edit starting on firstRow removed `removed` line breaks and inserted
        // `inserted`. Returns the exceptions it removed, in pre-edit rows.
        std::vector<EolException> ApplyEdit(std::uint32_t firstRow, std::uint32_t removed, std::uint32_t inserted);
        void Restore(std::span<const EolException> exceptions);

        // AppendExternal: the tail's `tailBreaks` breaks become rows firstRow.. with tail's styles.
        void AppendRows(std::uint32_t firstRow, const EolMap& tail, std::uint32_t tailBreaks);

        [[nodiscard]] std::size_t MemoryBytes() const noexcept
        {
            return sizeof(EolMap) + m_exceptions.capacity() * sizeof(EolException);
        }
        [[nodiscard]] static std::string_view Bytes(Eol eol) noexcept;

        friend bool operator==(const EolMap&, const EolMap&) = default;

    private:
        Eol m_dominant = Eol::LF;
        std::vector<EolException> m_exceptions;   // sorted by row, unique rows, never the dominant style
    };
}
