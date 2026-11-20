#pragma once

// Who opens what (text editor spec s5.6, D15), the pure half: opener ids,
// the editor.files.openWith map ("key=opener;..."; the settings system has
// no map type, Arcane/Config/CVarTypes.hpp), file groups, and ResolveOpener
// -- the one decision every open route takes through FileOpener. No ImGui,
// no Win32; OpenerIdTest drives it directly.

#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace Arcane::Editor::Openers
{
    enum class OpenerKind : std::uint8_t { ArcaneText, VisualStudio, SystemDefault, Custom, Dedicated };

    struct OpenerId
    {
        OpenerKind  kind = OpenerKind::ArcaneText;
        std::string custom;   // Custom only: the CustomEditor id

        static OpenerId ArcaneText()    { return { OpenerKind::ArcaneText, {} }; }
        static OpenerId VisualStudio()  { return { OpenerKind::VisualStudio, {} }; }
        static OpenerId SystemDefault() { return { OpenerKind::SystemDefault, {} }; }
        static OpenerId Dedicated()     { return { OpenerKind::Dedicated, {} }; }
        static OpenerId Custom(std::string id) { return { OpenerKind::Custom, std::move(id) }; }
        friend bool operator==(const OpenerId&, const OpenerId&) = default;
    };

    // "arcaneText" | "visualStudio" | "systemDefault" | "dedicated" | "custom:<id>".
    [[nodiscard]] std::string FormatOpenerId(const OpenerId& id);
    [[nodiscard]] std::optional<OpenerId> ParseOpenerId(std::string_view text);
    // [a-z0-9][a-z0-9_-]* -- never ';', '=' or ':', so it embeds in the map text.
    [[nodiscard]] bool IsValidCustomId(std::string_view id);
    // The detected presets' ids (TE7-7 offers them as custom programs with
    // these ids): vscode, sublime, notepadpp, rider, clion, nvim-wt. A
    // project's config may never name one (D-R6: a preset resolves to a
    // program); TE7-3 says so in its Problems row.
    [[nodiscard]] std::vector<std::string_view> PresetIds();
    [[nodiscard]] bool IsPresetId(std::string_view id);

    // The three group keys of editor.files.openWith (spec s5.6).
    inline constexpr std::string_view kGroupSource = "source";   // the nine C/C++ extensions
    inline constexpr std::string_view kGroupText   = "text";     // any other text file
    inline constexpr std::string_view kGroupAsset  = "asset";    // files an Arcane editor opens
    // editor.files.openWith's default: C/C++ -> Visual Studio, other text -> the
    // Arcane Text Editor, assets -> their Arcane editor (spec s5.6 "Defaults").
    // USER 2026-10-26 (plan rev 3): off Windows the external openers are not
    // supported in v1, so C/C++ default to the Arcane Text Editor there.
#if defined(_WIN32)
    inline constexpr std::string_view kDefaultOpenWith = "source=visualStudio;text=arcaneText;asset=dedicated";
#else
    inline constexpr std::string_view kDefaultOpenWith = "source=arcaneText;text=arcaneText;asset=dedicated";
#endif
    // The source group's built-in opener (the step-5 default and the Preferences row's default).
    [[nodiscard]] inline OpenerId BuiltInSourceOpener()
    {
#if defined(_WIN32)
        return OpenerId::VisualStudio();
#else
        return OpenerId::ArcaneText();
#endif
    }

    // .c .cc .cpp .cxx .h .hh .hpp .hxx .inl, any case, with or without the
    // dot -- TE2-15's IsCppSourcePath list, never a second copy (CANON B18).
    [[nodiscard]] bool IsSourceExtension(std::string_view extension);
    // A map key: the group keys pass through lowercased, anything else is an
    // extension normalised by Text::NormaliseExtension (TE3-3).
    [[nodiscard]] std::string NormaliseKey(std::string_view key);
    // `path`'s extension as UTF-8 (never throws on a non-ASCII path), lowercase with its dot.
    [[nodiscard]] std::string ExtensionOf(const std::filesystem::path& path);

    struct OpenWithEntry
    {
        std::string key;   // ".ext" or a group key
        OpenerId    opener;
    };

    // Parses "key=opener;key=opener". Malformed entries are skipped (ValidateOpenWith
    // names them); a repeated key keeps its first position and its last value.
    [[nodiscard]] std::vector<OpenWithEntry> ParseOpenWith(std::string_view text);
    [[nodiscard]] std::string FormatOpenWith(std::span<const OpenWithEntry> entries);
    // `text` with `key` mapped to `opener` (replaced in place, else appended);
    // nullopt removes the key.
    // A Custom opener whose id fails IsValidCustomId is refused (the map comes back
    // unchanged). The result is re-formatted from ParseOpenWith, so malformed
    // hand-written entries in `text` are dropped.
    [[nodiscard]] std::string SetOpenWith(std::string_view text, std::string_view key,
                                          const std::optional<OpenerId>& opener);
    // A key SetOpenWith will write: no ';', '=', whitespace, '/' or '\\' (persisted,
    // it would re-parse as other entries). `key` is NormaliseKey'd first.
    [[nodiscard]] bool IsValidOpenWithKey(std::string_view key);
    // One message per entry ParseOpenWith skipped, in order.
    [[nodiscard]] std::vector<std::string> ValidateOpenWith(std::string_view text);

    enum class FileGroup : std::uint8_t { Source, Text, Asset, Binary };

    struct FileFacts
    {
        bool openInTextDocument = false;   // an Arcane TextDocument already shows this file
        bool hasDedicatedEditor = false;   // a DocumentHost extension factory takes it
        bool isText = false;               // the file sniffs as text
    };
    // hasDedicatedEditor: a DEDICATED Arcane editor's factory takes the file
    // (DocumentHost::HasDedicatedFactory, TE2-19) -- never the text routes, which
    // take every text file and would put all of them in the asset group.

    // Asset when an Arcane editor opens it, else Source for the nine C/C++
    // extensions, else Text or Binary by the sniff.
    [[nodiscard]] FileGroup GroupOf(const std::filesystem::path& path, const FileFacts& facts);

    enum class ResolveReason : std::uint8_t { AlreadyOpen, Explicit, Extension, Group, BuiltInDefault };

    struct Resolution
    {
        OpenerId                 opener;
        ResolveReason            reason = ResolveReason::BuiltInDefault;
        std::string              matchedKey;   // ".lua" / "text" (Extension / Group)
        std::vector<std::string> skipped;      // entries passed over, with why
    };

    // Explicit -> already open in a TextDocument -> the extension entry -> the
    // group key -> the group's built-in default (source: Visual Studio, asset:
    // dedicated, text: Arcane Text Editor, binary: system default). Dedicated
    // for a file with no Arcane editor, or a custom id not in `customIds`, is
    // skipped and named in `skipped`.
    [[nodiscard]] Resolution ResolveOpener(const std::filesystem::path& path, const FileFacts& facts,
                                           std::span<const OpenWithEntry> openWith,
                                           std::span<const std::string> customIds,
                                           const std::optional<OpenerId>& explicitOpener = std::nullopt);

    // "Arcane Text Editor", "Visual Studio", "System default", "Custom program", "Arcane editor".
    [[nodiscard]] std::string_view OpenerDisplayName(OpenerKind kind);
}
