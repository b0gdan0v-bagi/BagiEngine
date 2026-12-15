#pragma once

#include <BECore/Types/Types.h>
#include <Widgets/PanelAssets/PanelSlots.h>
#include <Widgets/Terminal/TerminalView.h>
#include <imgui.h>

namespace BECore {

    class TerminalSession;

    /**
     * @brief The one drawer of `TerminalPanel.xml`: the cells of a `TerminalSession`, its keyboard and its wheel
     *
     * Owned by the panel's model, which registers it as the slot `terminalScreen` in its `Initialize` and takes it back when it dies. The
     * session outlives it. The slot only reads the session's view; the model's `Update` is what moves the session on.
     *
     * **The keyboard.** While the slot's child window has the focus it owns the keyboard: it claims every key of ImGui each frame (so the
     * routed hotkeys of the editor and ImGui's own navigation do not see a typed key), asks ImGui for the keyboard and for text input.
     * Escape and Tab are the program's. A click outside gives the focus back, as for any window.
     */
    class TerminalSlots {
    public:
        explicit TerminalSlots(TerminalSession& session) : _session(session) {}

        /// Registers the slot in the global `PanelSlots`; the handle ends with this object
        void Register();

        /// The next frame that draws the slot gives its child window the focus (the panel just opened: typing needs no click first)
        void RequestFocus() {
            _focusRequested = true;
        }

    private:
        void DrawTerminal();
        void DrawRows(const ImVec2& origin, float cellWidth, float cellHeight);
        void DrawCursor(const ImVec2& origin, float cellWidth, float cellHeight, bool focused);
        void HandleKeyboard(ImGuiID owner);
        void HandleWheel();

        TerminalSession& _session;
        PanelSlotHandle _slot;
        bool _focusRequested = false;
        float _wheelRemainder = 0.0f;  // the part of a line a trackpad's last frames did not make a whole line of
        String _typed;                 // the characters of one frame as UTF-8, kept for its capacity
    };

}  // namespace BECore
