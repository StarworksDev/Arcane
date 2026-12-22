#pragma once

// TextEditorView v1 (text editor spec s5.1): a custom ImGui widget over a
// TextModel. It draws the VISIBLE rows only (through the DisplayMap), a
// line-number gutter, the current-line tint, per-row selection rectangles,
// every caret, invalid bytes and control characters as hex boxes, and token
// colours when a source supplies them (TE3, SetRowColorRuns). It owns the
// keyboard while active (ImGui ActiveId, as InputText does), reads named keys
// and characters through TextInput (spec s5.5), reports the IME position at
// the primary caret, and zooms per document with Ctrl+mouse wheel.

#include "TextEditor/View/TextInput.hpp"
#include "TextEditor/View/TextLayout.hpp"
#include "TextEditor/View/TextMouse.hpp"
#include "TextEditor/View/TextModel.hpp"

#include <imgui.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace Arcane::Editor
{
    // A colour run starting at byteStart, until the next run (TE3's token runs, coloured).
    struct ViewColorRun
    {
        std::uint32_t byteStart = 0;
        ImU32         color = 0;
    };
    // Fill `out` (sorted by byteStart) for a buffer row and return true; false = draw the row plain.
    using RowColorRunsFn = std::function<bool(std::uint32_t bufferRow, std::vector<ViewColorRun>& out)>;

    struct TextViewFacts
    {
        std::uint32_t firstVisibleRow = 0;   // buffer row
        std::uint32_t visibleRows = 0;
        float  lineHeight = 0.0f;
        float  gutterWidth = 0.0f;
        ImVec2 textOrigin{};                 // screen position of row 0, column 0 (scroll applied)
        ImVec2 clipMin{}, clipMax{};         // the widget's visible rect
        ImVec2 caretScreen{};                // top-left of the primary caret
        bool   keyboardActive = false;
    };

    // The EditContext every command of the view takes (CANON A7). Default:
    // DefaultEditContext (TE2-11); TE4-24 installs TextDocument::MakeEditContext.
    using EditContextProvider = std::function<Text::EditContext(TextModel&)>;

    // The size a text view draws at: fontSize * zoom (the zoom kept to its own
    // clamp), clamped to editor.text.fontSize's reflected Range.
    [[nodiscard]] float EffectiveTextFontSize(float fontSize, float zoom);

    class TextEditorView
    {
    public:
        explicit TextEditorView(TextModel& model);
        // A view that owned the keyboard turns the hook's command mode off and gives the IME back.
        ~TextEditorView();
        // The view now shows another model (layout cache and pending reveal reset).
        // Reopen with Encoding does NOT rebind: it reloads the same buffer (TE2-15).
        void Rebind(TextModel& model);

        // Draws the widget into `size` (0 = the remaining region). `readOnly` blocks edits, never selection.
        // Starts with m_model->SyncDisplay().
        void Draw(const char* strId, const ImVec2& size, bool readOnly);

        void SetRowColorRuns(RowColorRunsFn fn) { m_rowRuns = std::move(fn); }
        [[nodiscard]] const RowColorRunsFn& RowColorRuns() const noexcept { return m_rowRuns; }   // tests: ask for a row's colours without a frame
        // Null restores the default (DefaultEditContext).
        void SetEditContextProvider(std::function<Text::EditContext(TextModel&)> provider) { m_contextProvider = std::move(provider); }
        // TE4-24: the installed provider (empty = DefaultEditContext); tests check the document's is installed.
        [[nodiscard]] const std::function<Text::EditContext(TextModel&)>& EditContextProvider() const { return m_contextProvider; }
        void Focus() { m_wantFocus = true; }
        void RevealOffset(Text::ByteOffset offset, bool center) { m_pendingReveal = { offset, center }; }
        [[nodiscard]] bool KeyboardActive() const noexcept { return m_facts.keyboardActive; }
        // The owning document was not drawn this frame (a hidden tab): a view that held the
        // keyboard gives it up -- command mode off, IME allowed -- since Draw cannot notice.
        void DropKeyboard();
        [[nodiscard]] float Zoom() const noexcept { return m_zoom; }
        void SetZoom(float zoom);
        [[nodiscard]] const TextViewFacts& Facts() const noexcept { return m_facts; }
        [[nodiscard]] TextModel& Model() noexcept { return *m_model; }

        // Accessors TE4-9 also adds (identical signatures): the text.* dispatch reads them.
        [[nodiscard]] Text::SelectionSet& Selections() noexcept { return Model().selections; }
        [[nodiscard]] const Text::SelectionSet& Selections() const noexcept { return m_model->selections; }
        [[nodiscard]] std::int32_t PageRows() const noexcept { return static_cast<std::int32_t>(std::max<std::uint32_t>(Facts().visibleRows, 2) - 1); }
        [[nodiscard]] bool Focused() const noexcept { return KeyboardActive(); }
        void EnsureCursorVisible() { RevealOffset(Model().selections.Primary().head, false); }
        void ZoomBy(int steps) { SetZoom(Zoom() * std::pow(1.1f, static_cast<float>(steps))); }   // one Ctrl+wheel notch per step
        void ResetZoom() { SetZoom(1.0f); }

    private:
        struct Geometry
        {
            ImVec2 textOrigin{};
            ImVec2 clipMin{}, clipMax{};
            float  gutterW = 0.0f;
            float  lineH = 0.0f;
            DisplayRowRange rows;
            const GlyphAdvances* glyphs = nullptr;
            std::uint32_t tab = 1;
        };

        void HandleMouse(const Geometry& g, bool hovered, bool readOnly);
        void HandleKeyboard(const Geometry& g, bool readOnly);
        void ApplyBaselineKey(Text::TextCommands& cmds, const TextKeyPress& k, bool readOnly);
        // The ONE place typed text enters the buffer (a run of the stream's
        // consecutive characters, UTF-8). TE4-22's auto-close filter wraps it.
        void InsertTyped(Text::TextCommands& cmds, std::string_view text, bool readOnly);
        [[nodiscard]] Text::EditContext MakeContext();   // the provider's context, or DefaultEditContext
        void ApplyPendingReveal(const Geometry& g);
        void DrawRows(const Geometry& g, bool active);
        void Activate();
        // Losing the keyboard: TextInputHook command mode off, the IME allowed again.
        void ReleaseKeyboard();
        [[nodiscard]] std::vector<Text::Selection> DisplayedSelections() const;
        [[nodiscard]] MouseHit HitAt(const Geometry& g, const ImVec2& screen);
        [[nodiscard]] MouseModel MakeMouseModel(const Geometry& g);
        void AutoScroll(const Geometry& g, const ImVec2& mouse);
        [[nodiscard]] ImVec2 ScreenPosOf(const Geometry& g, Text::ByteOffset offset);

        TextModel*      m_model;
        LineLayoutCache m_layouts;
        RowColorRunsFn  m_rowRuns;
        std::function<Text::EditContext(TextModel&)> m_contextProvider;
        TextViewFacts   m_facts;
        TextMouseGesture m_mouse;
        std::uint64_t    m_pressVersion = 0;   // the buffer version at Press: a drag over an edit is abandoned
        std::optional<std::pair<Text::ByteOffset, bool>> m_pendingReveal;
        std::vector<ViewColorRun> m_runs;
        std::string   m_batch;   // DrawRows' same-colour text batch, reused
        ImFont*       m_lastFont = nullptr;
        float         m_lastSize = 0.0f;
        std::uint64_t m_glyphGeneration = 0;
        float         m_maxLineWidth = 0.0f;
        float         m_zoom = 1.0f;
        double        m_lastInputTime = 0.0;
        ImGuiID       m_id = 0;
        bool          m_wantFocus = false;
        bool          m_warnedUnsupported = false;
    };
}
