#pragma once

#include <BECore/Types/Types.h>
#include <Widgets/PanelAssets/PanelSlots.h>
#include <Widgets/Terminal/TerminalView.h>
#include <imgui.h>

namespace BECore {

    class AgentAttachment;
    class TerminalSession;

    /**
     * @brief The one drawer of `TerminalChatPanel.xml`: the cells of a `TerminalSession`, its keyboard and its mouse
     *
     * Owned by a chat window, which registers it as the slot `terminalScreen` in its own `PanelSlots` and takes it back when it dies. It draws
     * the session it is given (the chat's, `SetSession`), owns none, and draws nothing for null; the session must outlive its time in the slot,
     * so the window hands over a new one (or null) before a chat closes. The slot only reads the session's view; the model's `Update` is what moves
     * the session on.
     *
     * **The keyboard.** While the slot's child window has the focus it owns the keyboard: it claims every key of ImGui each frame (so the
     * routed hotkeys of the editor and ImGui's own navigation do not see a typed key), asks ImGui for the keyboard and for text input.
     * Escape and Tab are the program's. A click outside gives the focus back, as for any window.
     *
     * **The attachment.** With one set, the typed and pasted text and the keys are told to it, and what it answers for an Enter is pasted right before
     * that Enter.
     *
     * **The mouse.** The wheel scrolls the scrollback. A program that asked for the mouse gets the wheel (a report per notch) and the
     * presses, releases and motion at the cell under the pointer instead, while the view is at the live screen.
     */
    class TerminalSlots {
    public:
        explicit TerminalSlots(TerminalSession* session = nullptr) : _session(session) {}

        /// What the slot draws and types into from the next frame; null draws nothing
        void SetSession(TerminalSession* session);

        [[nodiscard]] TerminalSession* GetSession() const {
            return _session;
        }

        /// What learns of the typing from the next frame; null for a program nothing goes with. It must outlive its time here
        void SetAttachment(AgentAttachment* attachment) {
            _attachment = attachment;
        }

        /// Registers the slot in @p slots, which must outlive this object (the handle ends with it): a chat window brings its own registry, so two
        /// windows do not replace each other's `terminalScreen`
        void Register(PanelSlots& slots);

        /// The next frame that draws the slot gives its child window the focus (the panel just opened: typing needs no click first)
        void RequestFocus() {
            _focusRequested = true;
        }

    private:
        void DrawTerminal();
        void DrawRows(const ImVec2& origin, float cellWidth, float cellHeight);
        void DrawCursor(const ImVec2& origin, float cellWidth, float cellHeight, bool focused);
        void HandleKeyboard(ImGuiID owner);
        void HandleMouse(const ImVec2& origin, float cellWidth, float cellHeight, bool hovered);
        void HandleWheel();

        TerminalSession* _session = nullptr;
        AgentAttachment* _attachment = nullptr;
        PanelSlotHandle _slot;
        bool _focusRequested = false;
        float _wheelLines = 0.0f;    // the part of a scrollback line a trackpad's last frames did not make a whole one of
        float _wheelNotches = 0.0f;  // the same in notches, for a program that hears the wheel
        uint16_t _mouseRow = 0;      // the cell nearest to where the pointer last was
        uint16_t _mouseCol = 0;
        uint8_t _heldButtons = 0;  // a bit per `TerminalMouseButton` the program was told is down
        String _typed;             // the characters of one frame as UTF-8, kept for its capacity
    };

}  // namespace BECore
