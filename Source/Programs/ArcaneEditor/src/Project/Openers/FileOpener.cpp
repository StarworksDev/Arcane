#include "Project/Openers/FileOpener.hpp"

#include "Project/Openers/CommandTemplate.hpp"   // PathUtf8, Utf8ToWide
#include "Settings/FileOpenerSettings.hpp"       // ReadFilesSettings (TE7-3: the trusted view, D-R6)

#include <Arcane/Base/Diagnostics.hpp>
#include <Arcane/Base/Log.hpp>
#include <Arcane/Config/CVarRegistry.hpp>

#include <algorithm>
#include <memory>
#include <utility>

namespace Arcane::Editor::Openers
{
    namespace
    {
        bool SamePath(const std::filesystem::path& a, const std::filesystem::path& b)
        {
            return a.lexically_normal() == b.lexically_normal();
        }
    }

    std::optional<FilePosition> PositionFrom(int line, int column) noexcept
    {
        if (line <= 0)
            return std::nullopt;
        return FilePosition{ static_cast<std::uint32_t>(line), static_cast<std::uint32_t>(column > 0 ? column : 1) };
    }

    std::string OpenerName(const OpenerId& opener, std::span<const CustomEditor> customs)
    {
        switch (opener.kind)
        {
            case OpenerKind::ArcaneText:    return "the Arcane Text Editor";
            case OpenerKind::VisualStudio:  return "Visual Studio";
            case OpenerKind::SystemDefault: return "the system default program";
            case OpenerKind::Dedicated:     return "its Arcane editor";
            case OpenerKind::Custom:
                if (const CustomEditor* e = FindCustomEditor(customs, opener.custom))
                    return e->name;
                return "custom:" + opener.custom;
        }
        return "the Arcane Text Editor";
    }

    FileOpener::FileOpener(FileOpenerBackends backends)
        : m_backends(std::move(backends))
    {
    }

    OpenResult FileOpener::Open(const std::filesystem::path& path, std::optional<FilePosition> at)
    {
        return Run(path, at, std::nullopt, nullptr);
    }

    OpenResult FileOpener::OpenWith(const std::filesystem::path& path, const OpenerId& opener, std::optional<FilePosition> at)
    {
        return Run(path, at, opener, nullptr);
    }

    OpenResult FileOpener::OpenWithProgram(const CustomEditor& program, const std::filesystem::path& path,
                                           std::optional<FilePosition> at)
    {
        return Run(path, at, std::nullopt, &program);
    }

    OpenResult FileOpener::AcceptOffer()
    {
        if (!m_offer)
            return {};
        const OpenFailure offered = *m_offer;
        m_offer.reset();
        return Run(offered.path, offered.at, OpenerId::ArcaneText(), nullptr);
    }

    void FileOpener::ClearFailures()
    {
        m_failures.clear();
        m_offer.reset();
        PublishFailures();
        // 7.15: the project switch cleared the Problems store; forget what was
        // published so the next refresh publishes the config rows again.
        m_configPublished.clear();
        m_configFresh = false;
        Arcane::Diagnostics::Publish(kConfigKey, std::span<const Arcane::Diagnostic>{});
    }

    FileFacts FileOpener::FactsFor(const std::filesystem::path& path) const
    {
        FileFacts facts;
        facts.openInTextDocument = m_backends.isOpenInTextDocument && m_backends.isOpenInTextDocument(path);
        facts.hasDedicatedEditor = m_backends.hasDedicatedEditor && m_backends.hasDedicatedEditor(path);
        facts.isText             = m_backends.isText && m_backends.isText(path);
        return facts;
    }

    void FileOpener::RefreshConfigProblems()
    {
        const std::shared_ptr<const Arcane::CVarSnapshot> snap = Arcane::CVarRegistry::Get().Snapshot();
        const std::uint64_t serial = snap ? snap->serial : 0;
        if (m_configFresh && serial == m_configSerial)
            return;
        m_configFresh = true;
        m_configSerial = serial;
        PublishConfig(ConfigProblems());
    }

    std::vector<FileOpener::ConfigRow> FileOpener::ConfigProblems() const
    {
        const FilesSettingsSnapshot s = ReadFilesSettings();
        std::vector<ConfigRow> out;
        const auto invalid = [&](std::string message) { out.push_back(ConfigRow{ "files.openWith.invalid", std::move(message) }); };
        for (const std::string& p : ValidateOpenWith(s.openWithText))
            invalid("editor.files.openWith: " + p);
        for (const std::string& p : s.customEditorsProblems)
            invalid(p);
        for (const std::string& p : s.refusals)
            out.push_back(ConfigRow{ "files.openWith.refused", p });
        // Entries that can never apply, whatever file is opened (the resolution
        // would skip them every time).
        const std::vector<std::string> ids = CustomEditorIds(s.customEditors);
        for (const OpenWithEntry& e : s.openWith)
        {
            const std::string entry = e.key + "=" + FormatOpenerId(e.opener);
            if (e.opener.kind == OpenerKind::Custom && std::find(ids.begin(), ids.end(), e.opener.custom) == ids.end())
                invalid("editor.files.openWith: " + entry + ": no such entry in editor.files.customEditors");
            else if (e.opener.kind == OpenerKind::Dedicated && (e.key == kGroupSource || e.key == kGroupText))
                invalid("editor.files.openWith: " + entry + ": a " + (e.key == kGroupSource ? "C or C++ source" : "text") +
                        " file has no Arcane editor (use asset=dedicated)");
            else if (e.opener.kind == OpenerKind::Dedicated && e.key.starts_with('.') &&
                     !(m_backends.hasDedicatedEditor && m_backends.hasDedicatedEditor(PathFromUtf8("x" + e.key))))
                invalid("editor.files.openWith: " + entry + ": no Arcane editor opens " + e.key + " files");
        }
        return out;
    }

    OpenResult FileOpener::Run(const std::filesystem::path& path, std::optional<FilePosition> at,
                               const std::optional<OpenerId>& explicitOpener, const CustomEditor* oneOff)
    {
        RefreshConfigProblems();   // the settings' rows -- never derived from this file (7.4)
        const FilesSettingsSnapshot settings = ReadFilesSettings();   // trusted entries and programs only (D-R6)
        const FileFacts facts = FactsFor(path);

        OpenResult result;
        if (oneOff)
        {
            result.opener = OpenerId::Custom(oneOff->id);
            result.reason = ResolveReason::Explicit;
        }
        else
        {
            const std::vector<std::string> ids = CustomEditorIds(settings.customEditors);
            const Resolution r = ResolveOpener(path, facts, settings.openWith, ids, explicitOpener);
            // Every settings-level skip is already a files:openWith row; an
            // explicit pick that cannot apply is the one left, and is logged.
            for (const std::string& s : r.skipped)
                if (s.starts_with("Open With="))
                    ARC_WARN("Open With: {}", s);
            result.opener = r.opener;
            result.reason = r.reason;
        }

        const OpenOutcome outcome = Dispatch(result.opener, path, at, settings.customEditors, oneOff);
        result.ok = outcome.ok;
        result.document = outcome.document;
        result.error = outcome.error;
        if (outcome.ok)
            NoteSuccess(path);
        else
            NoteFailure(OpenFailure{ path, result.opener,
                                     oneOff ? oneOff->name : OpenerName(result.opener, settings.customEditors),
                                     outcome.error, at,
                                     facts.isText && result.opener.kind != OpenerKind::ArcaneText });
        return result;
    }

    OpenOutcome FileOpener::Dispatch(const OpenerId& opener, const std::filesystem::path& path,
                                     std::optional<FilePosition> at, std::span<const CustomEditor> customs,
                                     const CustomEditor* oneOff)
    {
        const auto missing = [](const char* what) {
            return OpenOutcome{ false, std::string("this host has no ") + what + " opener", nullptr };
        };
        switch (opener.kind)
        {
            case OpenerKind::ArcaneText:
                return m_backends.openArcaneText ? m_backends.openArcaneText(path, at) : missing("Arcane Text Editor");
            case OpenerKind::Dedicated:
                return m_backends.openDedicated ? m_backends.openDedicated(path) : missing("dedicated editor");
            case OpenerKind::VisualStudio:
                return m_backends.openVisualStudio ? m_backends.openVisualStudio(path, at) : missing("Visual Studio");
            case OpenerKind::SystemDefault:
                return m_backends.openSystemDefault ? m_backends.openSystemDefault(path) : missing("system default");
            case OpenerKind::Custom:
            {
                const CustomEditor* e = oneOff ? oneOff : FindCustomEditor(customs, opener.custom);
                if (!e)
                    return OpenOutcome{ false, "custom:" + opener.custom + " is not defined in editor.files.customEditors", nullptr };
                return m_backends.openCustom ? m_backends.openCustom(*e, path, at) : missing("custom program");
            }
        }
        return OpenOutcome{ false, "unknown opener", nullptr };
    }

    void FileOpener::NoteFailure(OpenFailure failure)
    {
        if (failure.error.empty())
            failure.error = "unknown error";
        std::erase_if(m_failures, [&](const OpenFailure& f) { return SamePath(f.path, failure.path); });
        if (!failure.offerArcaneText && m_offer && SamePath(m_offer->path, failure.path))
            m_offer.reset();   // the same file failed again with nothing to offer
        if (failure.offerArcaneText)
        {
            m_offer = failure;
            ++m_offerSerial;
        }
        m_failures.push_back(std::move(failure));
        PublishFailures();
    }

    void FileOpener::NoteSuccess(const std::filesystem::path& path)
    {
        const std::size_t erased = std::erase_if(m_failures, [&](const OpenFailure& f) { return SamePath(f.path, path); });
        if (m_offer && SamePath(m_offer->path, path))
            m_offer.reset();
        if (erased > 0)
            PublishFailures();
    }

    void FileOpener::PublishFailures() const
    {
        std::vector<Arcane::Diagnostic> rows;
        rows.reserve(m_failures.size());
        for (const OpenFailure& f : m_failures)
        {
            Arcane::Diagnostic d;
            d.severity = Arcane::DiagSeverity::Warning;
            d.scope    = Arcane::DiagScope::Project;
            d.code     = "files.open.failed";
            d.message  = "Could not open " + PathUtf8(f.path.filename()) + " with " + f.openerName + ": " + f.error;
            d.detail   = f.offerArcaneText
                ? "The Arcane Text Editor can open it instead (right-click this row: Open With). "
                  "Change the default in Preferences > Editor > Files > Open With."
                : "Change the opener in Preferences > Editor > Files > Open With, or right-click this row: Open With.";
            d.locator  = Arcane::DiagLocator::File(PathUtf8(f.path), f.at ? static_cast<int>(f.at->line) : 0,
                                                   f.at ? static_cast<int>(f.at->column) : 0);
            rows.push_back(std::move(d));
        }
        Arcane::Diagnostics::Publish(kFailuresKey, rows);
    }

    void FileOpener::PublishConfig(std::vector<ConfigRow> problems)
    {
        if (problems == m_configPublished)
            return;
        std::vector<Arcane::Diagnostic> rows;
        rows.reserve(problems.size());
        for (const ConfigRow& p : problems)
        {
            Arcane::Diagnostic d;
            d.severity = Arcane::DiagSeverity::Warning;
            d.scope    = Arcane::DiagScope::Project;
            d.code     = p.code;
            d.message  = p.message;
            d.detail   = p.code == "files.openWith.refused"
                ? "A project's config cannot choose programs for you (it may pick the Arcane Text Editor, Visual Studio, "
                  "the system default or the asset's editor). Choose a program yourself on Preferences > Editor > Files > Open With."
                : "Fix it on Preferences > Editor > Files > Open With.";
            rows.push_back(std::move(d));
        }
        Arcane::Diagnostics::Publish(kConfigKey, rows);
        m_configPublished = std::move(problems);
    }
}
