#include "TextEditor/View/TextEditorView.hpp"

#include <Arcane/Text/Core/Utf8.hpp>   // Text::Utf8::Append: a character run of the stream -> UTF-8
#include "TextEditor/TextSettings.hpp"
#include "TextEditor/View/TextInput.hpp"
#include "TextEditor/View/TextInputHook.hpp"
#include "Widgets/EditorFonts.hpp"

#include <Arcane/Base/Log.hpp>
#include <Arcane/Config/CVarRegistry.hpp>
#include <Arcane/Config/Settings.hpp>
#include <Arcane/Core/Constant.hpp>

#include <imgui_internal.h>

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <string>

namespace Arcane::Editor
{
    namespace
    {
        ARC_CONSTANT("UI: a hex box's width in digit advances -- two hex digits plus side padding (spec s3.5)")
        constexpr float kHexBoxDigits = 2.6f;
        ARC_CONSTANT("UI: Ctrl+wheel zoom -- per-notch factor and the clamp of the per-document multiplier (spec s5.1)")
        constexpr float kZoomStep = 1.1f, kZoomMin = 0.5f, kZoomMax = 4.0f;
        ARC_CONSTANT("UI: editor.text.fontSize's reflected Range (TextSettings.cpp), used only before the cvar is registered")
        constexpr float kFontSizeMinFallback = 6.0f, kFontSizeMaxFallback = 72.0f;
        ARC_CONSTANT("UI timing: Dear ImGui InputText's caret blink -- period and visible part, seconds (imgui_widgets.cpp)")
        constexpr double kBlinkPeriod = 1.2, kBlinkOn = 0.8;

        class BakedAdvances final : public GlyphAdvances
        {
        public:
            explicit BakedAdvances(ImFontBaked* baked)
                : m_baked(baked), m_space(baked->GetCharAdvance(' ')), m_digit(baked->GetCharAdvance('0')) {}
            float Advance(char32_t cp) const override
            {
                // ImGui is built with 16-bit ImWchar: a code point past the BMP draws as the replacement glyph.
                return m_baked->GetCharAdvance(cp <= 0xFFFF ? static_cast<ImWchar>(cp)
                                                            : static_cast<ImWchar>(IM_UNICODE_CODEPOINT_INVALID));
            }
            float HexBoxAdvance() const override { return m_digit * kHexBoxDigits; }
            float SpaceAdvance() const override { return m_space; }
            [[nodiscard]] float DigitAdvance() const { return m_digit; }
        private:
            ImFontBaked* m_baked;
            float m_space;
            float m_digit;
        };

        Text::ByteOffset SelMin(const Text::Selection& s) { return std::min(s.anchor, s.head); }
        Text::ByteOffset SelMax(const Text::Selection& s) { return std::max(s.anchor, s.head); }
    }

    float EffectiveTextFontSize(float fontSize, float zoom)
    {
        // The reflected Range of editor.text.fontSize, read once from the registry
        // (cached only once the cvar exists); the zoom multiplier keeps its own clamp.
        static float s_min = 0.0f, s_max = 0.0f;
        if (s_max <= 0.0f)
        {
            if (const auto d = CVarRegistry::Get().Describe("editor.text.fontSize");
                d && d->min && d->max && d->min->type == CVarType::Float32 && d->max->type == CVarType::Float32)
            {
                s_min = d->min->AsFloat32();
                s_max = d->max->AsFloat32();
            }
        }
        const float lo = s_max > 0.0f ? s_min : kFontSizeMinFallback;
        const float hi = s_max > 0.0f ? s_max : kFontSizeMaxFallback;
        return std::clamp(fontSize * std::clamp(zoom, kZoomMin, kZoomMax), lo, hi);
    }

    TextEditorView::TextEditorView(TextModel& model) : m_model(&model) {}

    TextEditorView::~TextEditorView()
    {
        if (m_facts.keyboardActive)
            ReleaseKeyboard();   // a view torn down while it owned the keyboard leaves the hook as a text field expects it
    }

    void TextEditorView::DropKeyboard()
    {
        if (!m_facts.keyboardActive)
            return;
        ReleaseKeyboard();
        m_facts.keyboardActive = false;
    }

    void TextEditorView::ReleaseKeyboard()
    {
        // The hook is process-wide: in command mode it swallows WM_DEADCHAR, and with
        // the IME disallowed it takes the IME from the one SDL window. Left on past
        // this view's focus, dead keys and the IME break in every other ImGui text
        // field, so the view that loses the keyboard turns both back.
        TextInputHook& hook = TextInputHook::Get();
        hook.SetCommandMode(false);
        hook.SetImeAllowed(true);
    }

    void TextEditorView::Rebind(TextModel& model)
    {
        m_model = &model;
        m_layouts.Clear();
        m_pendingReveal.reset();
        m_maxLineWidth = 0.0f;
    }

    void TextEditorView::AddOverlay(ITextViewOverlay* overlay)
    {
        if (overlay && std::find(m_overlays.begin(), m_overlays.end(), overlay) == m_overlays.end())
            m_overlays.push_back(overlay);
    }

    void TextEditorView::RemoveOverlay(ITextViewOverlay* overlay) { std::erase(m_overlays, overlay); }

    void TextEditorView::SetZoom(float zoom)
    {
        m_zoom = std::clamp(zoom, kZoomMin, kZoomMax);
    }

    Text::EditContext TextEditorView::MakeContext()
    {
        m_model->SyncDisplay();   // whatever the provider does, the map it hands the commands is current
        return m_contextProvider ? m_contextProvider(*m_model) : DefaultEditContext(*m_model);
    }

    std::vector<Text::Selection> TextEditorView::DisplayedSelections() const
    {
        if (m_mouse.Active())
        {
            std::vector<Text::Selection> shown = m_mouse.Preview();
            std::sort(shown.begin(), shown.end(), [](const Text::Selection& a, const Text::Selection& b) { return SelMin(a) < SelMin(b); });
            return shown;   // drawn only: overlaps resolve when SetSelections merges on release
        }
        const auto all = m_model->selections.All();
        return std::vector<Text::Selection>(all.begin(), all.end());
    }

    void TextEditorView::Activate()
    {
        ImGuiWindow* window = ImGui::GetCurrentWindow();
        ImGui::SetActiveID(m_id, window);
        ImGui::SetFocusID(m_id, window);
        ImGui::FocusWindow(window);
        m_lastInputTime = ImGui::GetTime();
    }

    void TextEditorView::Draw(const char* strId, const ImVec2& size, bool readOnly)
    {
        m_model->SyncDisplay();   // the display map follows the buffer (TE4-12: and the folds) before any row math
        const TextSettings& settings = Arcane::Settings<TextSettings>();
        ImGuiIO& io = ImGui::GetIO();
        ImGui::PushFont(GetEditorFonts().text, EffectiveTextFontSize(settings.fontSize, m_zoom));   // null font = keep the current face (headless)
        const ImGuiWindowFlags flags = ImGuiWindowFlags_HorizontalScrollbar | ImGuiWindowFlags_NoMove
                                     | ImGuiWindowFlags_NoNavInputs | (io.KeyCtrl ? ImGuiWindowFlags_NoScrollWithMouse : 0);
        ImGui::BeginChild(strId, size, ImGuiChildFlags_None, flags);
        ImGuiWindow* window = ImGui::GetCurrentWindow();
        ImGuiContext& gctx = *ImGui::GetCurrentContext();
        m_id = window->GetID("##text");

        if (ImGui::GetFont() != m_lastFont || ImGui::GetFontSize() != m_lastSize)
        {
            m_lastFont = ImGui::GetFont();
            m_lastSize = ImGui::GetFontSize();
            ++m_glyphGeneration;
            m_maxLineWidth = 0.0f;
        }
        const BakedAdvances glyphs(ImGui::GetFontBaked());
        Geometry g;
        g.glyphs = &glyphs;
        g.tab = std::max<std::uint32_t>(1u, settings.tabSize);

        const ImRect inner = window->InnerRect;
        g.lineH = ImGui::GetTextLineHeightWithSpacing();
        g.clipMin = inner.Min;
        g.clipMax = inner.Max;
        // Row geometry from the buffer as it is NOW. Run once for input (hit-testing
        // a click, page size) and again after input, so the frame that edits draws
        // from the edited rows and a layout cache that has replayed the edit.
        const auto syncRows = [&]
        {
            m_model->SyncDisplay();
            m_layouts.Sync(m_model->buffer, m_glyphGeneration, g.tab);
            const std::uint32_t displayRows = m_model->display.DisplayRowCount();
            // TE4-9: TE2's numbers width, with a marker column and a fold column around it.
            m_gutter = Text::ComputeGutterColumns(
                GutterWidth(m_model->buffer.Text().LineCount(), glyphs.DigitAdvance(), settings.lineNumbers), g.lineH);
            g.gutterW = m_gutter.total;
            if (m_pendingTopRow)
            {
                // Applied to THIS frame's scroll (SetScrollY would only land next frame).
                const std::uint32_t top = std::min<std::uint32_t>(*m_pendingTopRow, displayRows > 0 ? displayRows - 1 : 0u);
                // +0.5 px keeps floor(scrollY / lineH) == top against float rounding; ImFont::RenderText truncates positions.
                window->Scroll.y = static_cast<float>(top) * g.lineH + 0.5f;
                m_pendingTopRow.reset();
            }
            g.textOrigin = ImVec2(inner.Min.x + g.gutterW - ImGui::GetScrollX(), inner.Min.y - ImGui::GetScrollY());
            g.rows = VisibleDisplayRows(ImGui::GetScrollY(), inner.GetHeight(), g.lineH, displayRows);
            m_firstDisplayRow = g.rows.last > g.rows.first ? g.rows.first : 0u;
            return displayRows;
        };
        syncRows();

        ImGui::ItemAdd(inner, m_id);
        const bool hovered = ImGui::ItemHoverable(inner, m_id, ImGuiItemFlags_None);

        const bool windowFocused = ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows);
        if (m_wantFocus || (windowFocused && gctx.ActiveId == 0))
        {
            Activate();
            m_wantFocus = false;
        }
        if (gctx.ActiveId == m_id)
        {
            ImGui::KeepAliveID(m_id);
            gctx.ActiveIdUsingNavDirMask = ~static_cast<ImU32>(0);
            ImGui::SetKeyOwner(ImGuiKey_Tab, m_id);   // ImGui's tabbing must not steal Tab
            // While an ActiveId is held ImGui::ItemHoverable refuses every other item (imgui.cpp
            // ItemHoverable), so a button above this view (the banner) or the view's own scrollbar
            // would lose its press. InputText's answer (imgui_widgets.cpp): allow the overlap
            // except while a drag is in progress.
            gctx.ActiveIdAllowOverlap = !io.MouseDown[0];
        }

        // A button going down while another window (or nothing) is under the mouse takes the keyboard away. ImGui
        // does not refocus another window while an ActiveId is held (a click on EMPTY space
        // there sets none), so without this the view would keep the keyboard, and with it
        // OwnsSharedVerbs: Ctrl+Z would still undo here after a click into the viewport.
        // Clearing it also lets ImGui's end-of-frame click-to-focus run this very frame, and
        // the release below drops the hook's command mode and gives the IME back.
        if (gctx.ActiveId == m_id && !m_mouse.Active())
            for (int button = 0; button < ImGuiMouseButton_COUNT; ++button)
                if (ImGui::IsMouseClicked(button) && gctx.HoveredWindow != window)   // the view's scrollbar belongs to `window`
                {
                    ImGui::ClearActiveID();
                    break;
                }

        HandleMouse(g, hovered, readOnly);
        const bool active = gctx.ActiveId == m_id;
        if (active)
            HandleKeyboard(g, readOnly);
        if (hovered && io.KeyCtrl && io.MouseWheel != 0.0f)
            SetZoom(m_zoom * (io.MouseWheel > 0.0f ? kZoomStep : 1.0f / kZoomStep));

        // Fix round 1: input may have edited the buffer -- re-sync the display map,
        // replay the edits into the layout cache and recompute the rows and the
        // content size before the reveal and the draw read them.
        const std::uint32_t displayRows = syncRows();
        const Text::Rope& rope = m_model->buffer.Text();
        const float widthGuess = static_cast<float>(rope.Summary().longestLineBytes) * glyphs.SpaceAdvance();
        ImGui::Dummy(ImVec2(g.gutterW + std::max(m_maxLineWidth, widthGuess) + glyphs.SpaceAdvance() * 4.0f,
                            static_cast<float>(displayRows) * g.lineH));
        ApplyPendingReveal(g);
        for (ITextViewOverlay* o : m_overlays)
            o->BeginFrame(*this);
        DrawRows(g, active);

        if (m_facts.keyboardActive && !active)
            ReleaseKeyboard();
        m_facts.keyboardActive = active;
        m_facts.lineHeight = g.lineH;
        m_facts.gutterWidth = g.gutterW;
        m_facts.textOrigin = g.textOrigin;
        m_facts.clipMin = g.clipMin;
        m_facts.clipMax = g.clipMax;
        m_facts.visibleRows = g.rows.last - g.rows.first;
        m_facts.firstVisibleRow = g.rows.last > g.rows.first ? m_model->display.DisplayRowToBuffer(g.rows.first) : 0;
        m_facts.caretScreen = ScreenPosOf(g, m_model->selections.Primary().head);

        if (active)
        {
            // SDL3 emits text only while some widget wants text input; the
            // composition window follows the primary caret (spec s5.1 IME).
            ImGuiPlatformImeData& ime = gctx.PlatformImeData;
            ime.WantVisible = !readOnly && TextInputHook::Get().ImeAllowed();
            ime.WantTextInput = true;
            ime.InputPos = ImVec2(m_facts.caretScreen.x - 1.0f, m_facts.caretScreen.y);
            ime.InputLineHeight = g.lineH;
            ime.ViewportId = window->Viewport->ID;
        }

        if (window->ScrollbarY)
        {
            const TextScrollbarPaint sp{ window->DrawList, this, ImGui::GetWindowScrollbarRect(window, ImGuiAxis_Y),
                                         m_model->display.DisplayRowCount() };
            for (ITextViewOverlay* o : m_overlays)
                o->Scrollbar(sp);
        }

        ImGui::EndChild();
        ImGui::PopFont();
    }

    MouseHit TextEditorView::HitAt(const Geometry& g, const ImVec2& screen)
    {
        const std::uint32_t count = m_model->display.DisplayRowCount();
        const float rel = (screen.y - g.textOrigin.y) / g.lineH;
        const std::uint32_t displayRow = count == 0 || rel <= 0.0f ? 0u : std::min<std::uint32_t>(count - 1, static_cast<std::uint32_t>(rel));
        const std::uint32_t row = count == 0 ? 0u : m_model->display.DisplayRowToBuffer(displayRow);
        const float x = screen.x - g.textOrigin.x;
        const Text::Rope& rope = m_model->buffer.Text();
        LineCursor cur(rope, row, m_layouts.Get(rope, row, *g.glyphs), *g.glyphs, g.tab);
        return MouseHit{ rope.LineStart(row) + cur.ColumnForX(x), row, x };
    }

    MouseModel TextEditorView::MakeMouseModel(const Geometry& g)
    {
        MouseModel m;
        // TE1's word range under this view's EditContext (CANON B14); off a word: a caret.
        m.wordAt = [this](Text::ByteOffset o)
        {
            return Text::TextCommands(m_model->buffer, m_model->selections, MakeContext())
                .WordRangeAt(o)
                .value_or(Text::ByteRange{ o, o });
        };
        m.lineWithBreak = [this](std::uint32_t row)
        {
            const Text::Rope& rope = m_model->buffer.Text();
            return Text::ByteRange{ rope.LineStart(row), row + 1 < rope.LineCount() ? rope.LineStart(row + 1) : rope.Size() };
        };
        m.offsetAtRowX = [this, g](std::uint32_t row, float x)
        {
            const Text::Rope& rope = m_model->buffer.Text();
            LineCursor cur(rope, row, m_layouts.Get(rope, row, *g.glyphs), *g.glyphs, g.tab);
            return rope.LineStart(row) + cur.ColumnForX(x);
        };
        return m;
    }

    void TextEditorView::AutoScroll(const Geometry& g, const ImVec2& mouse)
    {
        // Drag-select auto-scroll: the further outside, the faster (one pixel per pixel per frame).
        if (mouse.y < g.clipMin.y) ImGui::SetScrollY(std::max(0.0f, ImGui::GetScrollY() - (g.clipMin.y - mouse.y)));
        else if (mouse.y > g.clipMax.y) ImGui::SetScrollY(ImGui::GetScrollY() + (mouse.y - g.clipMax.y));
        const float textLeft = g.clipMin.x + g.gutterW;
        if (mouse.x < textLeft) ImGui::SetScrollX(std::max(0.0f, ImGui::GetScrollX() - (textLeft - mouse.x)));
        else if (mouse.x > g.clipMax.x) ImGui::SetScrollX(ImGui::GetScrollX() + (mouse.x - g.clipMax.x));
    }

    ImVec2 TextEditorView::ScreenPosOf(const Geometry& g, Text::ByteOffset offset)
    {
        const Text::Rope& rope = m_model->buffer.Text();
        const Text::Point p = rope.OffsetToPoint(std::min<Text::ByteOffset>(offset, rope.Size()));
        LineCursor cur(rope, p.row, m_layouts.Get(rope, p.row, *g.glyphs), *g.glyphs, g.tab);
        const std::uint32_t displayRow = m_model->display.BufferRowToDisplay(p.row);
        return ImVec2(g.textOrigin.x + cur.XForColumn(p.col), g.textOrigin.y + static_cast<float>(displayRow) * g.lineH);
    }

    void TextEditorView::HandleMouse(const Geometry& g, bool hovered, bool /*readOnly: selection by mouse is always allowed*/)
    {
        const ImGuiIO& io = ImGui::GetIO();
        // The gesture holds byte offsets from the press. If the buffer changed since
        // (typing, a Follow append, a reload), they are stale: abandon the drag and let
        // the live, edit-mapped selections stand.
        if (m_mouse.Active() && m_model->buffer.Version() != m_pressVersion)
            (void)m_mouse.Release();
        if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left))
        {
            Activate();
            // A press left of the text area is the gutter's: an overlay may consume it (bookmarks, fold arrows).
            if (io.MousePos.x < g.clipMin.x + g.gutterW && !m_overlays.empty())
            {
                const TextGutterClick click{ HitAt(g, io.MousePos).row, io.MousePos.x - g.clipMin.x, ImGuiMouseButton_Left, m_gutter };
                bool consumed = false;
                for (ITextViewOverlay* o : m_overlays)
                    if (o->GutterClicked(click)) { consumed = true; break; }
                if (consumed)
                    return;
            }
            m_pressVersion = m_model->buffer.Version();
            // The gesture wants the primary LAST (Shift+click extends it).
            std::vector<Text::Selection> current;
            for (const Text::Selection& s : m_model->selections.All())
                if (s.id != m_model->selections.Primary().id) current.push_back(s);
            current.push_back(m_model->selections.Primary());
            m_mouse.Press(HitAt(g, io.MousePos), ImGui::GetMouseClickedCount(ImGuiMouseButton_Left),
                          io.KeyCtrl, io.KeyShift, io.KeyAlt, current, MakeMouseModel(g));
        }
        if (!m_mouse.Active())
            return;
        if (ImGui::IsMouseDown(ImGuiMouseButton_Left))
        {
            if (!m_mouse.RemoveOnly())
                AutoScroll(g, io.MousePos);
            m_mouse.Drag(HitAt(g, io.MousePos), MakeMouseModel(g));
            return;
        }
        Text::TextCommands(m_model->buffer, m_model->selections, MakeContext()).SetSelections(m_mouse.Release());
        m_lastInputTime = ImGui::GetTime();
        m_pendingReveal = { m_model->selections.Primary().head, false };
    }

    void TextEditorView::ApplyBaselineKey(Text::TextCommands& cmds, const TextKeyPress& k, bool readOnly, std::uint32_t pageRows)
    {
        const bool plain = !k.ctrl && !k.alt;
        const bool ctrlOnly = k.ctrl && !k.alt;
        const bool extend = k.shift;
        switch (k.key)
        {
        case TextNamedKey::Left:     if (plain) cmds.MoveLeft(extend); break;
        case TextNamedKey::Right:    if (plain) cmds.MoveRight(extend); break;
        case TextNamedKey::Up:       if (plain) cmds.MoveUp(extend); break;
        case TextNamedKey::Down:     if (plain) cmds.MoveDown(extend); break;
        case TextNamedKey::Home:     if (plain) cmds.MoveLineStart(extend); else if (ctrlOnly) cmds.MoveDocumentStart(extend); break;
        case TextNamedKey::End:      if (plain) cmds.MoveLineEnd(extend); else if (ctrlOnly) cmds.MoveDocumentEnd(extend); break;
        case TextNamedKey::PageUp:   if (plain) cmds.MovePageUp(pageRows, extend); break;
        case TextNamedKey::PageDown: if (plain) cmds.MovePageDown(pageRows, extend); break;
        case TextNamedKey::Backspace: if (plain && !k.shift && !readOnly) cmds.Backspace(); break;
        case TextNamedKey::Delete:    if (plain && !k.shift && !readOnly) cmds.DeleteForward(); break;
        case TextNamedKey::Enter:     if (plain && !readOnly) cmds.Newline(); break;      // autoIndent per the context
        case TextNamedKey::Tab:       if (plain && !k.shift && !readOnly) cmds.Tab(); break;   // to the next tab stop, or a tab
        case TextNamedKey::Escape:
            if (plain && m_model->selections.Size() > 1)   // Esc collapses multiple cursors to the primary (Sublime)
                cmds.SingleSelection();
            break;
        case TextNamedKey::Insert:
            break;   // no overwrite mode in the text editor; TE5's vim layer maps Insert to <Insert>
        case TextNamedKey::Chord:
            break;   // rev-2 A12: chords are EditorActions' rows; HandleKeyboard skips them before this
        }
    }

    void TextEditorView::InsertTyped(Text::TextCommands& cmds, std::string_view text, bool readOnly)
    {
        if (!readOnly && !text.empty())
            cmds.InsertText(text);
    }

    void TextEditorView::HandleKeyboard(const Geometry& g, bool readOnly)
    {
        TextInputHook& hook = TextInputHook::Get();
        // D-R1 / Review Focus F5: the frame's SECOND PollFrame (the first runs before
        // the pump in EditorAppFrame) -- this frame's layout facts (the AltGr filter)
        // and the IME state, first. The window's own HWND (null off Win32 or headless:
        // the hook falls back to the focused window).
        const ImGuiViewport* viewport = ImGui::GetWindowViewport();
        hook.PollFrame(viewport ? viewport->PlatformHandleRaw : nullptr);
        // The hook's command MODE decides whose events are the stream (TE2-10 fix round 1).
        const TextInputFrame in = BuildTextInputFrame(
            ReadImGuiTextInput(hook.Layout().hasAltGr, hook.TakeCommandModeEvents(), hook.OwnsStream()));
        if (in.droppedUnsupported && !m_warnedUnsupported)
        {
            ARC_WARN("Text editor: a typed character outside the Basic Multilingual Plane was dropped "
                     "(ImGui is built with 16-bit ImWchar)");
            m_warnedUnsupported = true;
        }
        // Rev-2 A12: chord events ride the stream for vim (TE5a-22); the plain view
        // leaves chords to EditorActions, so a chord-only frame is no input here.
        const auto isChord = [](const TextInputEvent& e)
        {
            return e.kind == TextInputEventKind::Key && e.key.chordChar != 0;
        };
        if (std::all_of(in.events.begin(), in.events.end(), isChord))
            return;
        m_lastInputTime = ImGui::GetTime();
        const std::uint32_t pageRows = std::max<std::uint32_t>(1, std::max<std::uint32_t>(1, g.rows.last - g.rows.first) - 1);
        // D-R1: front to back, never grouped by kind. Consecutive characters go in as
        // one run (one typing step); a named key applies at its place in the stream.
        std::string run;
        // Every dispatch takes a FRESH context: MakeContext resyncs the DisplayMap,
        // so a command after an edit in the same frame sees the edited rows (a
        // context kept across a Newline would still map the old row count).
        const auto flush = [&]
        {
            if (run.empty())
                return;
            Text::TextCommands cmds(m_model->buffer, m_model->selections, MakeContext());
            InsertTyped(cmds, run, readOnly);
            run.clear();
        };
        for (const TextInputEvent& e : in.events)
        {
            if (e.kind == TextInputEventKind::Char)
            {
                Text::Utf8::Append(run, e.ch);
                continue;
            }
            if (isChord(e))
                continue;   // not the plain view's: EditorActions runs the chord's row
            flush();
            Text::TextCommands cmds(m_model->buffer, m_model->selections, MakeContext());
            ApplyBaselineKey(cmds, e.key, readOnly, pageRows);
        }
        flush();
        m_pendingReveal = { m_model->selections.Primary().head, false };
    }

    void TextEditorView::ApplyPendingReveal(const Geometry& g)
    {
        if (!m_pendingReveal)
            return;
        const float viewH = g.clipMax.y - g.clipMin.y;
        const float viewW = g.clipMax.x - g.clipMin.x - g.gutterW;
        const float margin = g.glyphs->SpaceAdvance() * 4.0f;
        // A window opened this frame (a scripted --open-path, an OpenAt) has no
        // laid-out text area yet: scrolling against a near-empty width pushes the
        // caret's column off the left edge. Keep the request until the view has a size.
        if (viewW <= margin * 2.0f || viewH < g.lineH)
            return;
        const auto [offset, center] = *m_pendingReveal;
        m_pendingReveal.reset();
        const ImVec2 p = ScreenPosOf(g, offset);
        const float y = p.y - g.textOrigin.y;
        const float x = p.x - g.textOrigin.x;
        const float scrollY = ImGui::GetScrollY();
        const float scrollX = ImGui::GetScrollX();
        if (center)
            ImGui::SetScrollY(std::max(0.0f, y - (viewH - g.lineH) * 0.5f));
        else if (y < scrollY)
            ImGui::SetScrollY(y);
        else if (y + g.lineH > scrollY + viewH)
            ImGui::SetScrollY(y + g.lineH - viewH);
        if (x < scrollX)
            ImGui::SetScrollX(std::max(0.0f, x - margin));
        else if (x + margin > scrollX + viewW)
            ImGui::SetScrollX(x + margin - viewW);
    }

    void TextEditorView::DrawRows(const Geometry& g, bool active)
    {
        const TextSettings& s = Arcane::Settings<TextSettings>();
        ImDrawList* dl = ImGui::GetWindowDrawList();
        const ImU32 textCol = ImGui::GetColorU32(ImGuiCol_Text);
        const ImU32 dimCol = ImGui::GetColorU32(ImGuiCol_TextDisabled);
        const ImU32 selCol = ImGui::GetColorU32(ImGuiCol_TextSelectedBg);
        const ImU32 caretCol = ImGui::GetColorU32(ImGuiCol_InputTextCursor);
        const ImU32 gutterBg = ImGui::GetColorU32(ImGuiCol_WindowBg);
        ImFont* font = ImGui::GetFont();
        const float fontSize = ImGui::GetFontSize();

        const Text::Rope& rope = m_model->buffer.Text();
        const std::vector<Text::Selection> sels = DisplayedSelections();
        const Text::Selection primary = m_model->selections.Primary();
        const std::uint32_t caretRow = rope.OffsetToPoint(primary.head).row;
        const bool caretVisible = active && (!s.caretBlink || std::fmod(ImGui::GetTime() - m_lastInputTime, kBlinkPeriod) < kBlinkOn);
        const float caretW = std::max(1.0f, std::floor(g.lineH / 16.0f));
        const float textLeft = g.clipMin.x + g.gutterW;
        const float x0 = textLeft - g.textOrigin.x;
        const float x1 = g.clipMax.x - g.textOrigin.x;

        std::string rowText;
        dl->PushClipRect(ImVec2(textLeft, g.clipMin.y), g.clipMax, true);
        for (std::uint32_t dr = g.rows.first; dr < g.rows.last; ++dr)
        {
            const std::uint32_t row = m_model->display.DisplayRowToBuffer(dr);
            const float y = g.textOrigin.y + static_cast<float>(dr) * g.lineH;
            const Text::ByteOffset lineStart = rope.LineStart(row);
            const Text::ByteOffset lineEnd = rope.LineEnd(row);
            const LineLayout& layout = m_layouts.Get(rope, row, *g.glyphs);
            m_maxLineWidth = std::max(m_maxLineWidth, layout.width);
            LineCursor cur(rope, row, layout, *g.glyphs, g.tab);

            // The overlays' background (current line, rulers, search matches) goes under selections and text.
            rope.CopyTo({ lineStart, lineEnd }, rowText);
            const TextRowPaint paint{ dl, this, row, dr, ImVec2(textLeft, y), ImVec2(g.clipMax.x, y + g.lineH), g.textOrigin.x, rowText,
                                      g.glyphs->SpaceAdvance(),
                                      [&cur, ox = g.textOrigin.x](std::uint32_t byteCol) { return ox + cur.XForColumn(byteCol); } };
            for (ITextViewOverlay* o : m_overlays)
                o->RowBackground(paint);

            // Selections touching this row: sorted and disjoint, so binary-search the first.
            auto it = std::partition_point(sels.begin(), sels.end(), [&](const Text::Selection& sel) { return SelMax(sel) < lineStart; });
            for (; it != sels.end() && SelMin(*it) <= lineEnd + 1; ++it)
            {
                if (it->anchor == it->head)
                    continue;
                const Text::ByteOffset lo = SelMin(*it), hi = SelMax(*it);
                if (lo > lineEnd) break;
                const float xa = lo <= lineStart ? 0.0f : cur.XForColumn(static_cast<std::uint32_t>(lo - lineStart));
                const float xb = hi > lineEnd ? layout.width + g.glyphs->SpaceAdvance()
                                              : cur.XForColumn(static_cast<std::uint32_t>(hi - lineStart));
                dl->AddRectFilled(ImVec2(g.textOrigin.x + xa, y), ImVec2(g.textOrigin.x + xb, y + g.lineH), selCol);
            }

            // Text: same-colour Text clusters batch into one AddText; tabs and hex boxes break a batch.
            m_runs.clear();
            const bool colored = m_rowRuns && m_rowRuns(row, m_runs);
            std::size_t runIndex = 0;
            const auto colorAt = [&](std::uint32_t byte) -> ImU32
            {
                if (!colored || m_runs.empty()) return textCol;
                while (runIndex + 1 < m_runs.size() && m_runs[runIndex + 1].byteStart <= byte) ++runIndex;
                return m_runs[runIndex].byteStart <= byte ? m_runs[runIndex].color : textCol;
            };
            std::string& batch = m_batch;   // fix round 1: one buffer reused across rows and frames
            batch.clear();
            float batchX = 0.0f;
            ImU32 batchCol = textCol;
            const auto flush = [&]
            {
                if (!batch.empty())
                    dl->AddText(font, fontSize, ImVec2(g.textOrigin.x + batchX, y), batchCol, batch.data(), batch.data() + batch.size());
                batch.clear();
            };
            cur.ForEachVisible(x0, x1, [&](const LayoutCluster& c, std::string_view bytes)
            {
                if (c.kind == ClusterKind::Text)
                {
                    const ImU32 col = colorAt(c.byte);
                    if (batch.empty() || col != batchCol) { flush(); batchX = c.x; batchCol = col; }
                    batch.append(bytes);
                    return;
                }
                flush();
                if (c.kind == ClusterKind::HexBox)
                {
                    const ImVec2 a(g.textOrigin.x + c.x + 1.0f, y + 1.0f);
                    const ImVec2 b(g.textOrigin.x + c.x + c.width - 1.0f, y + g.lineH - 1.0f);
                    dl->AddRect(a, b, dimCol);
                    char hex[3] = {};
                    std::snprintf(hex, sizeof(hex), "%02X", static_cast<unsigned>(static_cast<unsigned char>(bytes[0])));
                    const float small = fontSize * 0.75f;
                    const ImVec2 ts = font->CalcTextSizeA(small, FLT_MAX, 0.0f, hex);
                    dl->AddText(font, small, ImVec2((a.x + b.x - ts.x) * 0.5f, (a.y + b.y - ts.y) * 0.5f), dimCol, hex);
                }
            });
            flush();

            // Carets on this row (every selection's head).
            if (caretVisible)
                for (const Text::Selection& sel : sels)
                    if (sel.head >= lineStart && sel.head <= lineEnd)
                    {
                        const float cx = g.textOrigin.x + cur.XForColumn(static_cast<std::uint32_t>(sel.head - lineStart));
                        dl->AddRectFilled(ImVec2(cx, y), ImVec2(cx + caretW, y + g.lineH), caretCol);
                    }
            for (ITextViewOverlay* o : m_overlays)
                o->RowForeground(paint);
        }
        dl->PopClipRect();

        // The gutter stays put horizontally.
        dl->PushClipRect(g.clipMin, ImVec2(textLeft, g.clipMax.y), true);
        dl->AddRectFilled(g.clipMin, ImVec2(textLeft, g.clipMax.y), gutterBg);
        const float digit = static_cast<const BakedAdvances*>(g.glyphs)->DigitAdvance();
        const bool gutterHovered = ImGui::IsMouseHoveringRect(g.clipMin, ImVec2(textLeft, g.clipMax.y));
        for (std::uint32_t dr = g.rows.first; dr < g.rows.last; ++dr)
        {
            const std::uint32_t row = m_model->display.DisplayRowToBuffer(dr);
            const float rowY = g.textOrigin.y + static_cast<float>(dr) * g.lineH;
            const TextGutterPaint gutterPaint{ dl, this, row, dr, ImVec2(g.clipMin.x, rowY), ImVec2(textLeft, rowY + g.lineH), m_gutter,
                                               gutterHovered };
            for (ITextViewOverlay* o : m_overlays)
                o->Gutter(gutterPaint);
            const std::optional<std::uint32_t> n = GutterNumber(row, caretRow, s.lineNumbers);
            if (!n)
                continue;
            const std::string label = std::to_string(*n);
            const float w = font->CalcTextSizeA(fontSize, FLT_MAX, 0.0f, label.c_str()).x;
            // Right-aligned inside the numbers column, one digit from its right edge.
            dl->AddText(font, fontSize,
                        ImVec2(g.clipMin.x + m_gutter.numbersX + m_gutter.numbersW - digit - w, g.textOrigin.y + static_cast<float>(dr) * g.lineH),
                        row == caretRow ? textCol : dimCol, label.c_str());
        }
        dl->PopClipRect();
    }
}
