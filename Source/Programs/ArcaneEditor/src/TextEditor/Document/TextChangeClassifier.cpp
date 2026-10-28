#include "TextEditor/Document/TextChangeClassifier.hpp"

namespace Arcane::Editor
{
    namespace
    {
        bool IsUtf16(Text::TextEncoding e) { return e == Text::TextEncoding::Utf16LE || e == Text::TextEncoding::Utf16BE; }

        std::uint16_t Unit16(std::string_view bytes, std::size_t at, Text::TextEncoding e)
        {
            const auto b0 = static_cast<std::uint8_t>(bytes[at]);
            const auto b1 = static_cast<std::uint8_t>(bytes[at + 1]);
            return e == Text::TextEncoding::Utf16LE ? static_cast<std::uint16_t>(b0 | (b1 << 8))
                                                : static_cast<std::uint16_t>((b0 << 8) | b1);
        }

        // Expected length of a UTF-8 sequence from its lead byte; 0 = not a lead.
        std::size_t Utf8SequenceLength(std::uint8_t lead)
        {
            if (lead < 0x80) return 1;
            if ((lead & 0xE0) == 0xC0) return 2;
            if ((lead & 0xF0) == 0xE0) return 3;
            if ((lead & 0xF8) == 0xF0) return 4;
            return 0;
        }
    }

    std::uint64_t AppendWindowStart(std::uint64_t oldSize)
    {
        return oldSize > kAppendWindowBytes ? oldSize - kAppendWindowBytes : 0;
    }

    DiskChange ClassifyDiskChange(const SyncedFileState& synced, const FileStamp& now,
                                  std::optional<std::uint64_t> windowHashNow)
    {
        if (!now.exists)
            return synced.stamp.exists ? DiskChange::Deleted : DiskChange::None;
        if (!synced.stamp.exists)
            return DiskChange::Recreated;
        if (now.size == synced.stamp.size && now.mtime == synced.stamp.mtime)
            return DiskChange::None;
        if (synced.selfSave.valid && now.size == synced.selfSave.size && now.mtime == synced.selfSave.mtime)
            return DiskChange::SelfSave;
        if (now.size < synced.stamp.size)
            return DiskChange::Truncated;
        if (now.size > synced.stamp.size && windowHashNow && *windowHashNow == synced.windowHash)
            return DiskChange::Appended;
        return DiskChange::Rewritten;
    }

    DiskAction DecideDiskAction(DiskChange change, bool dirty, bool readOnly, bool tailSplitsCrLf)
    {
        const bool mayReplaceText = !dirty || readOnly;
        switch (change)
        {
        case DiskChange::None:      return DiskAction::Ignore;
        case DiskChange::SelfSave:  return DiskAction::AcceptSelfSave;
        case DiskChange::Deleted:   return DiskAction::DeletedBanner;
        case DiskChange::Appended:
            if (!mayReplaceText) return DiskAction::DirtyBanner;
            return tailSplitsCrLf ? DiskAction::SilentReload : DiskAction::AppendTail;
        case DiskChange::Truncated:
        case DiskChange::Rewritten:
        case DiskChange::Recreated:
            return mayReplaceText ? DiskAction::SilentReload : DiskAction::DirtyBanner;
        }
        return DiskAction::Ignore;
    }

    std::size_t CompleteTailLength(std::string_view tail, Text::TextEncoding encoding)
    {
        if (encoding == Text::TextEncoding::Windows1252)
            return tail.size();
        if (IsUtf16(encoding))
        {
            std::size_t n = tail.size() & ~std::size_t{ 1 };
            if (n >= 2)
            {
                const std::uint16_t last = Unit16(tail, n - 2, encoding);
                if (last >= 0xD800 && last <= 0xDBFF)
                    n -= 2;   // a high surrogate waits for its low half
            }
            return n;
        }
        // UTF-8: find the last lead byte within 3 bytes of the end; if its
        // sequence runs past the end, the tail stops before it.
        const std::size_t size = tail.size();
        for (std::size_t back = 1; back <= 4 && back <= size; ++back)
        {
            const auto b = static_cast<std::uint8_t>(tail[size - back]);
            if ((b & 0xC0) == 0x80)
                continue;   // a continuation byte: keep looking for its lead
            const std::size_t len = Utf8SequenceLength(b);
            if (len == 0 || len <= back)
                return size;          // ASCII, an invalid lead, or a complete sequence
            return size - back;       // the sequence is cut: hold it back
        }
        return size;                  // only continuation bytes: invalid bytes, each its own cluster
    }

    std::uint16_t LastUnitOf(std::string_view bytes, Text::TextEncoding encoding)
    {
        if (IsUtf16(encoding))
            return bytes.size() >= 2 ? Unit16(bytes, (bytes.size() & ~std::size_t{ 1 }) - 2, encoding) : 0;
        return bytes.empty() ? 0 : static_cast<std::uint8_t>(bytes.back());
    }

    bool TailSplitsCrLf(std::uint16_t lastUnit, std::string_view tail, Text::TextEncoding encoding)
    {
        if (lastUnit != u'\r')
            return false;
        if (IsUtf16(encoding))
            return tail.size() >= 2 && Unit16(tail, 0, encoding) == u'\n';
        return !tail.empty() && tail.front() == '\n';
    }
}
