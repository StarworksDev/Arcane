#pragma once

// FileOpener (text editor spec s5.6, D15): the ONE way the editor opens a
// file. Every route -- Asset Browser double-click / Enter, Problems and
// crash-report links, Open as Text, Open With, the IDE bridge's source rows,
// and spec 2's Goto Anything / Find in Files -- calls Open or OpenWith. The
// backends that actually open things are injected (FileOpenerWiring builds
// the app's), so this class is headless-testable; OpenersGuardTest fails any
// open path that bypasses it.
//
// Failure is never silent: a backend that fails publishes a Problems row
// under "files:open" naming the opener and the error, and -- for a text
// file whose opener was not the Arcane Text Editor -- arms the "Open in
// Arcane Text Editor instead" offer that OpenFailurePrompt shows. The
// settings' own problems (malformed or never-applicable entries, and the
// D-R6 refusals of a project's programs) publish under "files:openWith",
// recomputed when the settings change -- never per opened file.

#include "Project/Openers/CustomEditors.hpp"
#include "Project/Openers/OpenerId.hpp"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace Arcane::Editor { class EditorDocument; }

namespace Arcane::Editor::Openers
{
    // 1-based line and column, the column in characters -- what compilers,
    // crash frames, DiagLocator and external editors speak. (Text::Point is
    // 0-based bytes; the Arcane backend converts.)
    struct FilePosition
    {
        std::uint32_t line = 1;
        std::uint32_t column = 1;
        friend bool operator==(const FilePosition&, const FilePosition&) = default;
    };
    // line <= 0 -> no position; column <= 0 -> column 1.
    [[nodiscard]] std::optional<FilePosition> PositionFrom(int line, int column) noexcept;

    struct OpenOutcome
    {
        bool ok = false;
        std::string error;                    // the Problems row's "<error>" when !ok
        EditorDocument* document = nullptr;   // set when an Arcane document shows the file
    };

    struct FileOpenerBackends
    {
        std::function<bool(const std::filesystem::path&)> isOpenInTextDocument;
        std::function<bool(const std::filesystem::path&)> hasDedicatedEditor;
        std::function<bool(const std::filesystem::path&)> isText;
        std::function<OpenOutcome(const std::filesystem::path&, std::optional<FilePosition>)> openArcaneText;
        std::function<OpenOutcome(const std::filesystem::path&)> openDedicated;
        std::function<OpenOutcome(const std::filesystem::path&, std::optional<FilePosition>)> openVisualStudio;
        std::function<OpenOutcome(const std::filesystem::path&)> openSystemDefault;
        std::function<OpenOutcome(const CustomEditor&, const std::filesystem::path&, std::optional<FilePosition>)> openCustom;
    };

    struct OpenResult
    {
        bool ok = false;
        OpenerId opener;
        ResolveReason reason = ResolveReason::BuiltInDefault;
        EditorDocument* document = nullptr;
        std::string error;
    };

    struct OpenFailure
    {
        std::filesystem::path path;
        OpenerId opener;
        std::string openerName;
        std::string error;
        std::optional<FilePosition> at;
        bool offerArcaneText = false;   // a text file, and the failed opener was not the Arcane Text Editor
    };

    // "the Arcane Text Editor", "Visual Studio", "the system default program",
    // "its Arcane editor", or a custom entry's name ("custom:<id>" when unknown).
    [[nodiscard]] std::string OpenerName(const OpenerId& opener, std::span<const CustomEditor> customs);

    class FileOpener
    {
    public:
        static constexpr std::string_view kFailuresKey = "files:open";
        static constexpr std::string_view kConfigKey   = "files:openWith";

        explicit FileOpener(FileOpenerBackends backends);

        // The file's opener decides (spec s5.6 resolution order).
        OpenResult Open(const std::filesystem::path& path, std::optional<FilePosition> at = std::nullopt);
        // A one-off choice: Open With, Open as Text (ArcaneText).
        OpenResult OpenWith(const std::filesystem::path& path, const OpenerId& opener,
                            std::optional<FilePosition> at = std::nullopt);
        // Open With > Choose... without "Always": a program not in editor.files.customEditors.
        OpenResult OpenWithProgram(const CustomEditor& program, const std::filesystem::path& path,
                                   std::optional<FilePosition> at = std::nullopt);

        // What the resolution decides on for `path`, from the backends: open in
        // a TextDocument, a dedicated Arcane editor takes it, it sniffs as text.
        // The Open With menus mark "(default)" with these same facts (7.13).
        [[nodiscard]] FileFacts FactsFor(const std::filesystem::path& path) const;
        // Republish the files:openWith rows if the registry published since the
        // last call (CVarSnapshot::serial). Open calls it; the app calls it every frame.
        void RefreshConfigProblems();

        [[nodiscard]] const std::optional<OpenFailure>& PendingOffer() const noexcept { return m_offer; }
        [[nodiscard]] std::uint64_t OfferSerial() const noexcept { return m_offerSerial; }   // bumps per new offer
        OpenResult AcceptOffer();                        // the offered file in the Arcane Text Editor
        void DismissOffer() noexcept { m_offer.reset(); }
        [[nodiscard]] std::span<const OpenFailure> Failures() const noexcept { return m_failures; }
        // Project switch: the files:open rows and the offer go; the published
        // files:openWith set is forgotten (and emptied), so the next
        // RefreshConfigProblems publishes it again into the cleared store (7.15).
        void ClearFailures();

    private:
        struct ConfigRow
        {
            std::string code;      // files.openWith.invalid | files.openWith.refused
            std::string message;
            friend bool operator==(const ConfigRow&, const ConfigRow&) = default;
        };

        OpenResult Run(const std::filesystem::path& path, std::optional<FilePosition> at,
                       const std::optional<OpenerId>& explicitOpener, const CustomEditor* oneOff);
        OpenOutcome Dispatch(const OpenerId& opener, const std::filesystem::path& path, std::optional<FilePosition> at,
                             std::span<const CustomEditor> customs, const CustomEditor* oneOff);
        void NoteFailure(OpenFailure failure);
        void NoteSuccess(const std::filesystem::path& path);
        void PublishFailures() const;
        [[nodiscard]] std::vector<ConfigRow> ConfigProblems() const;
        void PublishConfig(std::vector<ConfigRow> rows);

        FileOpenerBackends m_backends;
        std::vector<OpenFailure> m_failures;
        std::optional<OpenFailure> m_offer;
        std::uint64_t m_offerSerial = 0;
        std::vector<ConfigRow> m_configPublished;
        std::uint64_t m_configSerial = 0;   // the CVarSnapshot::serial the published rows were computed at
        bool m_configFresh = false;         // false: recompute on the next RefreshConfigProblems
    };
}
