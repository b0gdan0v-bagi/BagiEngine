#include "TerminalSlots.h"

#include <BECore/Text/Utf8.h>
#include <Widgets/ImGuiFonts.h>
#include <Widgets/ImGuiTheme.h>
#include <Widgets/Terminal/AgentAttachment.h>
#include <Widgets/Terminal/TerminalKeyMap.h>
#include <Widgets/Terminal/TerminalSession.h>
#include <cmath>
#include <imgui_internal.h>

namespace BECore {

    namespace {

        constexpr StringView kSlotName = "terminalScreen";

        /// The widest the grid is allowed to grow, so a huge panel cannot ask libvterm for a size that does not fit a `uint16_t`
        constexpr float kMaxGridSide = 1000.0f;
        /// A panel too short for the block under the screen keeps this many rows of it, and the window scrolls
        constexpr float kMinScreenRows = 3.0f;
        constexpr float kWheelLinesPerNotch = 3.0f;
        constexpr float kCursorBlinkSeconds = 1.06f;
        constexpr float kCursorOnFraction = 0.5f;
        constexpr float kCursorFillAlpha = 0.6f;
        constexpr float kBoldBrightening = 0.3f;
        constexpr float kStrikeHeightFraction = 0.5f;
        constexpr float kLineThickness = 1.0f;
        /// The widest character that sets the width of a cell: the monospace advance
        constexpr ImWchar kMeasuredCharacter = 'M';
        /// Below this a code point of typed text is a control character, which a key sends and the text does not
        constexpr ImWchar kFirstTypedCodePoint = 0x20;
        constexpr ImWchar kDelete = 0x7F;
        constexpr ImWchar kLastC1Control = 0x9F;

        struct MouseButton {
            ImGuiMouseButton imguiButton;
            TerminalMouseButton button;
        };

        constexpr MouseButton kMouseButtons[] = {
            {ImGuiMouseButton_Left, TerminalMouseButton::Left},
            {ImGuiMouseButton_Middle, TerminalMouseButton::Middle},
            {ImGuiMouseButton_Right, TerminalMouseButton::Right},
        };

        TerminalImGuiMods CurrentMods() {
            const ImGuiIO& io = ImGui::GetIO();
            return {io.KeyCtrl, io.KeyShift, io.KeyAlt, io.KeySuper};
        }

        uint16_t CellAt(float offset, float cellSize, uint16_t cellCount) {
            return static_cast<uint16_t>(std::clamp(std::floor(offset / cellSize), 0.0f, static_cast<float>(cellCount - 1)));
        }

        /// Adds @p amount to @p remainder and takes the whole part out of it
        int32_t TakeWhole(float& remainder, float amount) {
            remainder += amount;
            const float whole = std::trunc(remainder);
            remainder -= whole;
            return static_cast<int32_t>(whole);
        }

        ImU32 ToU32(const ImVec4& color) {
            return ImGui::ColorConvertFloat4ToU32(color);
        }

        ImU32 PaintColor(const TerminalPaint& paint, const ImGuiPalette& palette) {
            switch (paint.source) {
                case TerminalPaintSource::Rgb:
                    return IM_COL32(paint.r, paint.g, paint.b, 255);
                case TerminalPaintSource::DefaultBackground:
                    return ToU32(palette.windowBg);
                case TerminalPaintSource::DefaultForeground:
                default:
                    return ToU32(palette.text);
            }
        }

        /// Bold is the same face in a brighter colour: the mono font has no bold file
        ImU32 Brighten(ImU32 color) {
            const auto lift = [](ImU32 channel) { return static_cast<ImU32>(static_cast<float>(channel) + (255.0f - static_cast<float>(channel)) * kBoldBrightening); };
            const ImU32 r = lift((color >> IM_COL32_R_SHIFT) & 0xFF);
            const ImU32 g = lift((color >> IM_COL32_G_SHIFT) & 0xFF);
            const ImU32 b = lift((color >> IM_COL32_B_SHIFT) & 0xFF);
            const ImU32 a = (color >> IM_COL32_A_SHIFT) & 0xFF;
            return IM_COL32(r, g, b, a);
        }

        uint16_t GridSide(float available, float cell) {
            return static_cast<uint16_t>(std::clamp(std::floor(available / cell), 1.0f, kMaxGridSide));
        }

        bool IsTypedCodePoint(ImWchar codePoint) {
            return codePoint >= kFirstTypedCodePoint && codePoint != kDelete && !(codePoint > kDelete && codePoint <= kLastC1Control);
        }

    }  // namespace

    void TerminalSlots::Register(PanelSlots& slots) {
        _slot = slots.Register(kSlotName, [this] { DrawTerminal(); });
    }

    void TerminalSlots::SetSession(TerminalSession* session) {
        if (session != _session) {
            _session = session;
            _wheelLines = 0.0f;
            _wheelNotches = 0.0f;
            _heldButtons = 0;
        }
    }

    void TerminalSlots::DrawTerminal() {
        if (_session == nullptr) {
            return;
        }
        const ScopedMonoFont monoFont;
        ImVec2 available = ImGui::GetContentRegionAvail();
        const float cellWidth = std::max(ImGui::GetFontBaked()->GetCharAdvance(kMeasuredCharacter), 1.0f);
        const float cellHeight = std::max(ImGui::GetTextLineHeight(), 1.0f);
        if (available.x < cellWidth || available.y < cellHeight) {
            return;
        }
        available.y = std::max(available.y, kMinScreenRows * cellHeight);

        if (_focusRequested) {
            _focusRequested = false;
            ImGui::SetNextWindowFocus();
        }
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
        const bool visible = ImGui::BeginChild("##terminal", available, ImGuiChildFlags_None,
                                               ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoNavInputs | ImGuiWindowFlags_NoBackground);
        ImGui::PopStyleVar();
        if (visible) {
            // The session ignores a size it already has, so this costs a comparison in a steady frame
            _session->Resize(GridSide(available.y, cellHeight), GridSide(available.x, cellWidth));

            // An item under the picture: a click on it gives the child window the focus, and a drag moves nothing
            const ImVec2 origin = ImGui::GetCursorScreenPos();
            ImGui::InvisibleButton("##terminalInput", available);
            const bool focused = ImGui::IsWindowFocused();
            const bool hovered = ImGui::IsItemHovered();
            if (hovered) {
                ImGui::SetMouseCursor(ImGuiMouseCursor_TextInput);
            }

            ImDrawList& drawList = *ImGui::GetWindowDrawList();
            drawList.AddRectFilled(origin, ImVec2(origin.x + available.x, origin.y + available.y), ToU32(GetImGuiPalette().windowBg));
            DrawRows(origin, cellWidth, cellHeight);
            DrawCursor(origin, cellWidth, cellHeight, focused);

            HandleMouse(origin, cellWidth, cellHeight, hovered);
            HandleWheel();
            if (focused) {
                HandleKeyboard(ImGui::GetID("##terminalKeys"));
            }
        }
        ImGui::EndChild();
    }

    void TerminalSlots::DrawRows(const ImVec2& origin, float cellWidth, float cellHeight) {
        const TerminalView& view = _session->GetView();
        const ImGuiPalette& palette = GetImGuiPalette();
        ImDrawList& drawList = *ImGui::GetWindowDrawList();
        ImFont* const font = ImGui::GetFont();
        const float fontSize = ImGui::GetFontSize();

        for (uint16_t row = 0; row < view.GetRowCount(); ++row) {
            const TerminalRowView line = view.GetRow(row);
            const float top = origin.y + static_cast<float>(row) * cellHeight;
            const float y0 = std::floor(top);
            const float y1 = std::floor(top + cellHeight);
            for (const TerminalRun& run : line.runs) {
                const float left = origin.x + static_cast<float>(run.col) * cellWidth;
                const float x0 = std::floor(left);
                const float x1 = std::floor(origin.x + static_cast<float>(run.col + run.cellCount) * cellWidth);

                if (run.bg.source != TerminalPaintSource::DefaultBackground) {
                    drawList.AddRectFilled(ImVec2(x0, y0), ImVec2(x1, y1), PaintColor(run.bg, palette));
                }
                ImU32 foreground = PaintColor(run.fg, palette);
                if ((run.attributes & kTerminalAttrBold) != 0) {
                    foreground = Brighten(foreground);
                }
                if (run.textBytes > 0) {
                    const char* const text = line.text.data() + run.textOffset;
                    drawList.AddText(font, fontSize, ImVec2(x0, y0), foreground, text, text + run.textBytes);
                }
                if ((run.attributes & kTerminalAttrUnderline) != 0) {
                    drawList.AddLine(ImVec2(x0, y1 - kLineThickness), ImVec2(x1, y1 - kLineThickness), foreground, kLineThickness);
                }
                if ((run.attributes & kTerminalAttrStrike) != 0) {
                    const float middle = std::floor(top + cellHeight * kStrikeHeightFraction);
                    drawList.AddLine(ImVec2(x0, middle), ImVec2(x1, middle), foreground, kLineThickness);
                }
            }
        }
    }

    void TerminalSlots::DrawCursor(const ImVec2& origin, float cellWidth, float cellHeight, bool focused) {
        const TerminalViewCursor& cursor = _session->GetView().GetCursor();
        if (!cursor.visible) {
            return;
        }
        // Blinking only while it is typed into: an unfocused cursor is a steady outline
        if (focused && cursor.blink && std::fmod(ImGui::GetTime(), static_cast<double>(kCursorBlinkSeconds)) >= static_cast<double>(kCursorBlinkSeconds * kCursorOnFraction)) {
            return;
        }
        const TerminalScreen* const screen = _session->GetScreen();
        const float cells = (screen != nullptr && screen->GetCell(cursor.row, cursor.col).width == 2) ? 2.0f : 1.0f;
        const float x0 = std::floor(origin.x + static_cast<float>(cursor.col) * cellWidth);
        const float y0 = std::floor(origin.y + static_cast<float>(cursor.row) * cellHeight);
        const ImVec2 from(x0, y0);
        const ImVec2 to(std::floor(origin.x + (static_cast<float>(cursor.col) + cells) * cellWidth), std::floor(origin.y + static_cast<float>(cursor.row + 1) * cellHeight));
        ImDrawList& drawList = *ImGui::GetWindowDrawList();
        ImVec4 color = GetImGuiPalette().text;
        if (focused) {
            // A block that lets the glyph under it show through
            color.w = kCursorFillAlpha;
            drawList.AddRectFilled(from, to, ToU32(color));
        } else {
            drawList.AddRect(from, to, ToU32(color), 0.0f, ImDrawFlags_None, kLineThickness);
        }
    }

    void TerminalSlots::HandleMouse(const ImVec2& origin, float cellWidth, float cellHeight, bool hovered) {
        const TerminalScreen* const screen = _session->GetScreen();
        if (screen == nullptr) {
            return;
        }
        const ImGuiIO& io = ImGui::GetIO();
        if (ImGui::IsMousePosValid()) {
            _mouseRow = CellAt(io.MousePos.y - origin.y, cellHeight, screen->GetRows());
            _mouseCol = CellAt(io.MousePos.x - origin.x, cellWidth, screen->GetCols());
        }
        // Scrolled back, the program has other text in the cells the person points at
        const bool pointing = hovered && _session->GetView().GetScrollOffset() == 0 && _session->GetMouseMode() != TerminalMouseMode::Off;
        const uint8_t modifiers = GetTerminalModifiers(CurrentMods(), io.ConfigMacOSXBehaviors);
        if (pointing || _heldButtons != 0) {
            _session->SendMouseMove(_mouseRow, _mouseCol, modifiers);
        }
        for (const MouseButton& mouse : kMouseButtons) {
            const uint8_t bit = static_cast<uint8_t>(1U << static_cast<uint8_t>(mouse.button));
            if (pointing && ImGui::IsMouseClicked(mouse.imguiButton)) {
                _session->SendMouseButton(_mouseRow, _mouseCol, mouse.button, true, modifiers);
                _heldButtons |= bit;
            }
            // The state is asked, not the release event: the button may have come up while the slot was not drawn
            if ((_heldButtons & bit) != 0 && !ImGui::IsMouseDown(mouse.imguiButton)) {
                _session->SendMouseButton(_mouseRow, _mouseCol, mouse.button, false, modifiers);
                _heldButtons &= static_cast<uint8_t>(~bit);
            }
        }
    }

    void TerminalSlots::HandleWheel() {
        if (!ImGui::IsWindowHovered()) {
            _wheelLines = 0.0f;
            _wheelNotches = 0.0f;
            return;
        }
        const ImGuiIO& io = ImGui::GetIO();
        const float wheel = io.MouseWheel;
        if (wheel == 0.0f) {
            return;
        }
        // A positive wheel is up: further back in the scrollback. Once scrolled back, the wheel stays with the scrollback
        if (_session->GetView().GetScrollOffset() == 0 && _session->GetMouseMode() != TerminalMouseMode::Off) {
            const int32_t notches = TakeWhole(_wheelNotches, wheel);
            const TerminalMouseButton button = notches > 0 ? TerminalMouseButton::WheelUp : TerminalMouseButton::WheelDown;
            const uint8_t modifiers = GetTerminalModifiers(CurrentMods(), io.ConfigMacOSXBehaviors);
            bool heard = false;
            for (int32_t i = 0; i < std::abs(notches); ++i) {
                heard = _session->SendMouseButton(_mouseRow, _mouseCol, button, true, modifiers) || heard;
            }
            // A terminal reset leaves the mode stale (`TerminalScreen::GetMouseMode`): notches nothing was sent for scroll
            if (!heard) {
                _session->Scroll(static_cast<int32_t>(static_cast<float>(notches) * kWheelLinesPerNotch));
            }
            return;
        }
        _session->Scroll(TakeWhole(_wheelLines, wheel * kWheelLinesPerNotch));
    }

    void TerminalSlots::HandleKeyboard(ImGuiID owner) {
        ImGuiContext& context = *ImGui::GetCurrentContext();
        ImGuiIO& io = ImGui::GetIO();

        // Claimed every frame, not on a press: the editor's hotkeys run before the panels draw, and see the claim of the frame before
        for (int key = ImGuiKey_Tab; key <= ImGuiKey_Oem102; ++key) {
            ImGui::SetKeyOwner(static_cast<ImGuiKey>(key), owner);
        }
        ImGui::SetNextFrameWantCaptureKeyboard(true);
        // What starts the platform's text input (SDL sends characters only then) and what the other panels read to leave typed keys alone
        context.PlatformImeData.WantTextInput = true;

        const bool macBehaviors = io.ConfigMacOSXBehaviors;
        const TerminalImGuiMods mods = CurrentMods();
        const uint8_t modifiers = GetTerminalModifiers(mods, macBehaviors);
        const bool commandKey = HoldsTerminalCommandKey(mods, macBehaviors);

        _typed.clear();
        for (int i = 0; i < io.InputQueueCharacters.Size; ++i) {
            const ImWchar codePoint = io.InputQueueCharacters[i];
            if (IsTypedCodePoint(codePoint)) {
                Utf8::Append(_typed, static_cast<char32_t>(codePoint));
            }
        }
        // AltGr is Ctrl + Alt to ImGui: its characters are typed text, and its key is no stroke
        const bool altGrText = IsTerminalAltGrText(modifiers, !_typed.empty(), kTerminalInputPlatform);
        const bool mayBeAltGr = IsTerminalAltGrText(modifiers, true, kTerminalInputPlatform);

        bool dropTyped = commandKey || ((modifiers & kTerminalModCtrl) != 0 && !altGrText);
        for (int key = ImGuiKey_Tab; key <= ImGuiKey_Oem102; ++key) {
            const ImGuiKey imguiKey = static_cast<ImGuiKey>(key);
            if (!ImGui::IsKeyPressed(imguiKey, ImGuiInputFlags_Repeat, owner)) {
                continue;
            }
            if (IsTerminalPasteChord(imguiKey, mods, macBehaviors)) {
                if (const char* const clipboard = ImGui::GetClipboardText(); clipboard != nullptr) {
                    _session->Paste(clipboard);
                    if (_attachment != nullptr) {
                        _attachment->NoteTyped(clipboard);
                    }
                }
                continue;
            }
            if (commandKey || altGrText) {
                continue;
            }
            const Optional<TerminalKeyStroke> stroke = MapTerminalKey(imguiKey, modifiers);
            if (!stroke) {
                continue;
            }
            // A held AltGr key repeats as characters, at the system's pace; ImGui's own repeat would add strokes between them
            if (mayBeAltGr && stroke->isText && !ImGui::IsKeyPressed(imguiKey, ImGuiInputFlags_None, owner)) {
                continue;
            }
            if (_attachment != nullptr) {
                if (const StringView mention = _attachment->NoteStroke(*stroke); !mention.empty()) {
                    _session->Paste(mention);
                }
            }
            if (stroke->isText) {
                _session->SendText(StringView(&stroke->text, 1), stroke->modifiers);
                // The characters the same press made (Option + a is a different letter on macOS) are not what was meant
                dropTyped = true;
            } else {
                _session->SendKey(stroke->key, stroke->modifiers);
            }
        }

        if (!dropTyped && !_typed.empty()) {
            _session->SendText(_typed);
            if (_attachment != nullptr) {
                _attachment->NoteTyped(_typed);
            }
        }
    }

}  // namespace BECore
