#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Types/Types.h>
#include <BECore/Widgets/IWidget.h>
#include <Widgets/AssetInspector/AssetInspectorHost.h>

namespace BECore {

    class ControlService;
    class IDeserializer;
    struct AssetMovedEvent;
    struct AssetOpenRequestEvent;
    struct EditorCommandEvent;

    /**
     * @brief Draws the windows of the asset inspectors, one dockable window per asset, and opens one on `AssetOpenRequestEvent`
     *
     * The inspectors die with the widget, so it stands in `WidgetsConfig.xml` after `ImGuiWidget` and the panels whose state an inspector uses. The
     * windows: `Widgets/AssetInspector/CLAUDE.md`, "Windows". While it lives, the control API has `asset_open` and `asset_inspectors`
     * (`AssetInspectorControl.h`).
     */
    class AssetInspectorWidget : public IWidget {
        BE_CLASS(AssetInspectorWidget)
    public:
        /// The window the Scene Editor begins, which a scene file shows
        static constexpr const char* kSceneEditorWindow = "Scene Editor";

        AssetInspectorWidget() = default;
        ~AssetInspectorWidget() override;
        AssetInspectorWidget(const AssetInspectorWidget&) = delete;
        AssetInspectorWidget& operator=(const AssetInspectorWidget&) = delete;

        /// Registers the control methods on @p service instead of CoreManager's (a test); before `Initialize`, and it must outlive the widget
        void SetControlService(ControlService& service) {
            _control = &service;
        }

        bool Initialize(IDeserializer& deserializer) override;
        void Update() override;
        void Draw() override {}

        /// `AssetInspectorHost::Open`; for a scene file the next `Update` shows the Scene Editor. Needs no ImGui frame
        AssetOpenResult Open(StringView path);

        /// The windows. A test sets the host's seams before the first open
        [[nodiscard]] AssetInspectorHost& GetHost() {
            return _host;
        }

    private:
        void OnOpenRequest(const AssetOpenRequestEvent& event);
        void OnAssetMoved(const AssetMovedEvent& event);
        void OnCommand(const EditorCommandEvent& event);
        /// Where the window @p window begins: the place of the one it replaces, else its own cascaded one
        static void PlaceWindow(AssetInspectorWindow& window);
        /// @p focused is set to the path of @p window when it has the focus
        void DrawWindow(AssetInspectorWindow& window, PoolString& focused);
        void DrawCommonPart(AssetInspectorWindow& window) const;
        static void ShowSceneEditor();

        AssetInspectorHost _host;
        PoolString _focusedPath;             ///< the window that had the focus in the frame before, empty with none
        ControlService* _control = nullptr;  ///< where the control methods are registered; set by `Initialize` at the latest
        bool _registered = false;
        bool _sceneEditorAsked = false;
    };

}  // namespace BECore
