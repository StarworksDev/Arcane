#pragma once
// The one-line strip a dedicated editor draws under its toolbar for an
// external change (text editor spec s5.4): the "History cleared" note after a
// clean reload, or the conflict banner (Reload / Keep mine) when the document
// had unsaved changes. Model + one Draw; the model is what the tests drive.
#include <functional>
#include <string>
#include <string_view>
#include <utility>

namespace Arcane::Editor
{
    class ExternalChangeStrip
    {
    public:
        static constexpr std::string_view kHistoryClearedText =
            "History cleared: the file was changed outside this editor";

        void NoteHistoryCleared() { m_conflict = false; m_reload = {}; m_history = true; }
        // Replaces a showing History-cleared note: that note described an
        // earlier reload, and Keep mine must not bring it back afterwards.
        void NoteConflict(std::string fileName, std::function<void()> reloadDiscardingMine)
        {
            m_history = false;
            m_conflict = true;
            m_file = std::move(fileName);
            m_reload = std::move(reloadDiscardingMine);
        }
        void Dismiss() { m_history = false; m_conflict = false; m_reload = {}; }
        // The banner's buttons (Draw calls them; tests call them directly).
        void ChooseReload() { auto run = std::move(m_reload); m_conflict = false; m_reload = {}; if (run) run(); }
        void ChooseKeepMine() { m_conflict = false; m_reload = {}; }

        [[nodiscard]] bool HistoryNoteShown() const noexcept { return m_history; }
        [[nodiscard]] bool ConflictShown() const noexcept { return m_conflict; }
        // Draws the strip inside the caller's window; false (nothing drawn) when empty.
        bool Draw();

    private:
        bool m_history = false;
        bool m_conflict = false;
        std::string m_file;
        std::function<void()> m_reload;
    };
}
