#pragma once
// Text editor spec s5.4 echo test (finding 6.2): the size and FNV-1a hash of
// the bytes a document last loaded or saved. An mtime event from the 1 Hz
// asset poll is then told from a real change whether or not the document was
// edited since its save.
#include <cstdint>
#include <filesystem>

namespace Arcane::Editor
{
    class DiskSnapshot
    {
    public:
        // Record the file's current bytes. An unreadable file leaves the snapshot invalid.
        void Capture(const std::filesystem::path& file);
        // True when the file's bytes differ from the capture, the file cannot be
        // read, or nothing was captured (cannot tell -> treat as changed).
        [[nodiscard]] bool FileDiffers(const std::filesystem::path& file) const;
        [[nodiscard]] bool Valid() const noexcept { return m_valid; }

    private:
        std::uint64_t m_size = 0;
        std::uint64_t m_hash = 0;
        bool          m_valid = false;
    };
}
