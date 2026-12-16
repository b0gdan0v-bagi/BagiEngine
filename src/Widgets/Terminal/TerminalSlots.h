#pragma once

#include <BECore/Types/Types.h>
#include <Widgets/PanelAssets/PanelSlots.h>
#include <Widgets/Terminal/TerminalView.h>
#include <imgui.h>

namespace BECore {

    class TerminalSession;

    /// The height in em of the `compose` child of `TerminalPanel.xml`, which sits under the screen; the screen leaves this much room (`SetBottomReserveEm`)
    inline constexpr float kTerminalComposeHeightEm = 7.0f;

    /**
     * @brief The one drawer of `TerminalPanel.xml`: the cells of a `TerminalSession`, its keyboard and its wheel
     *
     * Owned by the panel's model, which registers it as the slot `terminalScreen` in its `Initialize` and takes it back when it dies. It draws the
     * session it is given (the active tab's, `SetSession`), owns none, and draws nothing for null; the session must outlive its time in the slot,
     * so the model hands over a new one (or null) before a tab closes. The slot only reads the session's view; the model's `Update` is what moves
     * the session on.
     *
     * **The keyboard.** While the slot's child window has the focus it owns the keyboard: it claims every key of ImGui each frame (so the
     * routed hotkeys of the editor and ImGui's own navigation do not see a typed key), asks ImGui for the keyboard and for text input.
     * Escape and Tab are the program's. A click outside gives the focus back, as for any window.
     */
    class TerminalSlots {
    public:
        explicit TerminalSlots(TerminalSession* session = nullptr) : _session(session) {}

        /// What the slot draws and types into from the next frame; null draws nothing
        void SetSession(TerminalSession* session);

        [[nodiscard]] TerminalSession* GetSession() const {
            return _session;
        }

        /// Room in em of the panel's font that the slot leaves under its child window, plus one item spacing; 0 fills all the free space
        void SetBottomReserveEm(float em);

        /// Registers the slot in the global `PanelSlots`; the handle ends with this object
        void Register();
        /// Registers it in @p slots instead, which must outlive this object: a chat window brings its own registry, so two windows do not replace each
        /// other's `terminalScreen`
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
        void HandleWheel();

        TerminalSession* _session = nullptr;
        PanelSlotHandle _slot;
        bool _focusRequested = false;
        float _bottomReserveEm = 0.0f;
        float _wheelRemainder = 0.0f;  // the part of a line a trackpad's last frames did not make a whole line of
        String _typed;                 // the characters of one frame as UTF-8, kept for its capacity
    };

}  // namespace BECore
