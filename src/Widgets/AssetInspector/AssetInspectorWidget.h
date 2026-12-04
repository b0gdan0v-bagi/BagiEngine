#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Types/Types.h>
#include <BECore/Widgets/IWidget.h>
#include <Widgets/AssetInspector/AssetInspectorHost.h>

namespace BECore {

    class IDeserializer;
    struct AssetOpenRequestEvent;

    /**
     * @brief Draws the windows of the asset inspectors, one dockable window per asset, and opens one on `AssetOpenRequestEvent`
     *
     * The inspectors die with the widget, so it stands in `WidgetsConfig.xml` after `ImGuiWidget` and the panels whose state an inspector uses. The
     * windows: `Widgets/AssetInspector/CLAUDE.md`, "Windows".
     */
    class AssetInspectorWidget : public IWidget {
        BE_CLASS(AssetInspectorWidget)
    public:
        AssetInspectorWidget() = default;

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
        /// @p focused is set to the path of @p window when it has the focus
        void DrawWindow(AssetInspectorWindow& window, PoolString& focused);
        void DrawCommonPart(AssetInspectorWindow& window) const;
        static void ShowSceneEditor();

        AssetInspectorHost _host;
        PoolString _focusedPath;  ///< the window that had the focus in the frame before, empty with none
        bool _sceneEditorAsked = false;
    };

}  // namespace BECore
