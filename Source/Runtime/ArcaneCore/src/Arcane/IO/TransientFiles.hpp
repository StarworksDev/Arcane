#pragma once

// The `.arctmp~` rule (text editor spec s5.3). A text save writes
// `<name>.arctmp~<pid>-<n>` beside its target -- and, while ReplaceFileW runs,
// a `<name>.arctmp~<pid>-<n>.bak` backup -- then replaces the target. Every
// scan of project files asks THIS predicate, so a save never shows up as a
// created, deleted or imported file: the asset registry (ScanContent /
// AddContent / AddFile / PeekId), mid-session content discovery
// (ContentDiscovery.cpp) and the cook's source enumeration (CookSession.cpp).
// Header-only, in ArcaneCore so every scanner can include it: ArcaneEngine
// (AssetRegistry), ArcaneEditor and ArcaneAssetPipeline (which sees ArcaneCore only).

#include <filesystem>
#include <string>
#include <string_view>

namespace Arcane
{
    // What every transient save file's NAME contains (never a folder's).
    inline constexpr std::string_view kTransientSaveMarker = ".arctmp~";

    [[nodiscard]] inline bool IsTransientSaveFile(const std::filesystem::path& p)
    {
        const std::u8string name = p.filename().u8string();
        const std::u8string_view marker(reinterpret_cast<const char8_t*>(kTransientSaveMarker.data()),
                                        kTransientSaveMarker.size());
        return name.find(marker) != std::u8string::npos;
    }
}
