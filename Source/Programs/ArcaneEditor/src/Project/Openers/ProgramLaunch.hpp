#pragma once

// Launching a custom program opener (text editor spec s5.6): resolve the
// exe, expand its argument template (CommandTemplate), CreateProcessW it
// DETACHED in its own console (CREATE_NEW_CONSOLE: a console program like
// nvim or wt never shares the editor's; GUI programs ignore the flag), and
// map every failure to words the Problems row shows. Batch files are
// refused: Windows runs them through cmd.exe, which re-parses arguments by
// different rules, so a {file} could no longer be quoted safely.

#include "Project/Openers/CommandTemplate.hpp"
#include "Project/Openers/CustomEditors.hpp"

#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>

namespace Arcane::Editor::Openers
{
    enum class LaunchError : std::uint8_t
    {
        None,
        NoProgram,          // the entry names no exe
        ProgramNotFound,    // not an existing file, not on PATH
        BatchFileRefused,   // .bat / .cmd
        TemplateError,      // ExpandTemplate refused the args
        AccessDenied,
        NotAProgram,        // ERROR_BAD_EXE_FORMAT
        NeedsElevation,     // ERROR_ELEVATION_REQUIRED
        Failed,             // any other CreateProcessW error
        Unsupported,        // not Windows
    };

    struct LaunchResult
    {
        LaunchError   error = LaunchError::None;
        std::string   message;      // what the Problems row says after "with <program>: "
        std::uint32_t processId = 0;
        [[nodiscard]] bool Ok() const noexcept { return error == LaunchError::None; }
    };

    // How LaunchCustomEditor starts the program. Production callers pass the
    // default (the new console shows: nvim / wt are meant to be seen).
    // hideWindow creates the new console hidden -- for the [witness] test,
    // which must open no window on the desk (controller ruling, TE7-5).
    struct LaunchOptions
    {
        bool hideWindow = false;
    };

    // The STARTUPINFOW show-window choice for `options`, as plain numbers on
    // every platform: dwFlags (0, or STARTF_USESHOWWINDOW = 0x1) and
    // wShowWindow (SW_HIDE = 0 when hidden; unused when dwFlags is 0).
    struct LaunchStartupWindow
    {
        std::uint32_t flags = 0;
        std::uint16_t showWindow = 0;
    };
    [[nodiscard]] LaunchStartupWindow StartupWindowFor(const LaunchOptions& options) noexcept;

    [[nodiscard]] LaunchError ClassifyCreateProcessError(std::uint32_t win32Error) noexcept;
    [[nodiscard]] std::string DescribeLaunchError(LaunchError error);

    // A file that CreateProcessW can be pointed at: GetFileAttributesW says it
    // exists and is not a directory. It never follows a reparse point, so a
    // Store app's execution alias (WindowsApps\wt.exe, an AppExecLink, which
    // std::filesystem::is_regular_file reports as not a file) counts.
    [[nodiscard]] bool ProgramFileExists(const std::filesystem::path& path);
    // .bat / .cmd in any case, compared after stripping the trailing dots and
    // spaces Win32 path normalisation drops ("x.cmd." and "x.cmd " are x.cmd).
    [[nodiscard]] bool IsBatchFile(const std::filesystem::path& exe);
    // CreateProcessW's creation flags: CREATE_NEW_CONSOLE, plus
    // CREATE_BREAKAWAY_FROM_JOB on the first attempt (the program outlives an
    // editor in a kill-on-close job). Numeric values on every platform.
    [[nodiscard]] std::uint32_t LaunchCreationFlags(bool breakaway) noexcept;
    // True for ERROR_ACCESS_DENIED: the editor's job forbids breakaway, so the
    // launch is retried once without it.
    [[nodiscard]] bool RetryWithoutBreakaway(std::uint32_t win32Error) noexcept;

    // An absolute path that ProgramFileExists -> itself (normalised); a bare
    // name -> the first `<dir>\<name>` or `<dir>\<name>.EXE` on `searchPath`
    // that ProgramFileExists (.EXE only: a .cmd on PATH is found verbatim and
    // then refused as a batch file); anything else (relative with a folder,
    // an alternate data stream, empty, missing) -> empty.
    [[nodiscard]] std::filesystem::path ResolveProgram(std::string_view exe, std::string_view searchPath);
    [[nodiscard]] std::filesystem::path ResolveProgram(std::string_view exe);   // the process PATH
    // The process PATH as UTF-8 (GetEnvironmentVariableW on Windows) -- shared with preset detection.
    [[nodiscard]] std::string ProcessPathVariable();

    // Resolve, expand EffectiveArgs(editor), launch. The working directory is
    // the project root when it exists, else the program's folder.
    LaunchResult LaunchCustomEditor(const CustomEditor& editor, const TemplateContext& context,
                                    const LaunchOptions& options = {});
}
