#include "Documents/DiskSnapshot.hpp"

#include "TextEditor/Document/TextSavePlan.hpp"   // HashBytes (TE2-3, FNV-1a 64)

#include <fstream>
#include <iterator>
#include <optional>
#include <string>

namespace Arcane::Editor
{
    namespace
    {
        std::optional<std::string> ReadAll(const std::filesystem::path& file)
        {
            std::ifstream in(file, std::ios::binary);
            if (!in)
                return std::nullopt;
            std::string bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
            if (in.bad())
                return std::nullopt;
            return bytes;
        }
    }

    void DiskSnapshot::Capture(const std::filesystem::path& file)
    {
        const std::optional<std::string> bytes = ReadAll(file);
        m_valid = bytes.has_value();
        m_size = bytes ? bytes->size() : 0u;
        m_hash = bytes ? HashBytes(*bytes) : 0u;
    }

    bool DiskSnapshot::FileDiffers(const std::filesystem::path& file) const
    {
        if (!m_valid)
            return true;
        const std::optional<std::string> bytes = ReadAll(file);
        return !bytes || bytes->size() != m_size || HashBytes(*bytes) != m_hash;
    }
}
