#pragma once

#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Types/Types.h>
#include <BECore/Widgets/PanelAssets/PanelAssetHolder.h>
#include <BECore/Widgets/PanelAssets/PanelDataSources.h>
#include <Widgets/EditorLayout/EditorChatWindows.h>
#include <Widgets/Feedback/AgentChangesView.h>
#include <Widgets/PanelAssets/PanelInterpreter.h>
#include <Widgets/PanelAssets/PanelSlots.h>
#include <Widgets/Terminal/TerminalChatModel.h>
#include <Widgets/Terminal/TerminalChats.h>
#include <Widgets/Terminal/TerminalSlots.h>
#include <imgui.h>

namespace BECore {

    /**
     * @brief The dock window of one chat (`<title>###chat<id>`): its model, its interpreter over `TerminalChatPanel.xml`, its screen slot and the cards of `AgentChanges`
     *
     * A window owns what two windows must not share: the model (source `chat` of its own `PanelDataSources`, the global one behind it), the registry of
     * slots (so two windows do not replace each other's `terminalScreen`) and the interpreter's input buffer. The asset is the widget's `PanelAssetHolder`,
     * prepared again here when its version moves. The list and the holder outlive the window.
     *
     * A window runs a clicked command on its own model, since the command bus cannot say which window clicked; a command its model does not own goes out as
     * `EditorCommandEvent`. A window is registered in `EditorChatWindows` for as long as it lives (PanelDock docks the registered windows into the chat column). The widget calls `Update` (the model,
     * the focus requests) and then `Draw` each frame. Nothing is drawn in a paged layout (the Terminal is hidden on a phone) or once the chat is gone; the widget erases a window whose `IsClosed()` is
     * true, never inside a draw.
     */
    class TerminalChatWindow {
    public:
        /// @p begin is a new window: it begins the chat at once when the server listens and takes the keyboard once; a restored window does neither
        TerminalChatWindow(TerminalChats& chats, TerminalChatId id, const PanelAssetHolder& asset, bool begin);
        TerminalChatWindow(const TerminalChatWindow&) = delete;
        TerminalChatWindow& operator=(const TerminalChatWindow&) = delete;

        /// The model's frame and the focus requests it left; a new window's one-time begin
        void Update();

        /// Builds the ImGui window. @p dockHint is the dock node of the window drawn before this one: a window that has no place of its own yet docks there
        void Draw(ImGuiID dockHint);

        [[nodiscard]] bool IsClosed() const {
            return _model->IsClosed();
        }

        [[nodiscard]] TerminalChatModel& GetModel() {
            return *_model;
        }

        /// What `Begin` gets, for a test: the title with the mark of an ended program and `###chat<id>`
        [[nodiscard]] const String& GetWindowName() const {
            return _windowName;
        }

        /// The dock node the window was in when it was last drawn, 0 when it floats or was not drawn
        [[nodiscard]] ImGuiID GetDockId() const {
            return _dockId;
        }

    private:
        void SyncWindowName();
        void PrepareAsset();
        void DrawBanner() const;
        void RunClick();

        TerminalChats& _chats;
        const TerminalChatId _id;
        const PanelAssetHolder& _asset;
        // Declaration order is destruction order backwards: the handle and the slot go before what they point at
        PanelSlots _panelSlots;
        PanelDataSources _sources;
        IntrusivePtr<TerminalChatModel> _model;
        PanelInterpreter _interpreter;
        PanelDrawResult _result;
        TerminalSlots _screen;
        AgentChangesView _changes;
        PanelSourceHandle _handle;
        String _windowName;
        EditorChatWindowHandle _layoutHandle;  // PanelDock finds the window by `###chat<id>`
        String _shownTitle;
        TerminalSessionPhase _shownPhase = TerminalSessionPhase::NotStarted;
        uint32_t _preparedVersion = 0;
        ImGuiID _dockId = 0;
        bool _beginOnUpdate = false;
        bool _drawn = false;
    };

}  // namespace BECore
