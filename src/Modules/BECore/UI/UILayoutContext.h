#pragma once

#include <BECore/Math/Rect.h>
#include <BECore/Renderer/ViewTransform.h>

namespace BECore {

    /**
     * @brief Everything the layout of a canvas depends on besides its own tree and settings.
     *
     * A canvas keeps its layout until this changes (operator==) or it is invalidated. Sizes are in render output
     * pixels unless a field says otherwise.
     */
    struct UILayoutContext {
        float outputWidth = 0.0f;  ///< the size of what is drawn into: the back buffer, or the editor viewport's target
        float outputHeight = 0.0f;
        float pixelDensity = 1.0f;    ///< output pixels per window unit (IMainWindow::GetPixelDensity)
        float displayScale = 1.0f;    ///< the user's display scale of the monitor (IMainWindow::GetDisplayScale)
        Rect safeArea;                ///< the part of the output that notches and system bars leave free; empty means the whole output
        float userScale = 1.0f;       ///< the accessibility UI scale (UISettings::userScale)
        float sceneViewWidth = 0.0f;  ///< the scene's view size in scene units (0: the scene has none), for SceneView and World canvases
        float sceneViewHeight = 0.0f;
        Rect worldBox;                  ///< World canvases: the node's unturned box (NodeBox.h) in scene units
        ViewTransform cameraTransform;  ///< World canvases: the scene's 2D camera (Scene::GetCameraTransform())

        [[nodiscard]] bool operator==(const UILayoutContext& other) const {
            return outputWidth == other.outputWidth && outputHeight == other.outputHeight && pixelDensity == other.pixelDensity && displayScale == other.displayScale && safeArea == other.safeArea &&
                   userScale == other.userScale && sceneViewWidth == other.sceneViewWidth && sceneViewHeight == other.sceneViewHeight && worldBox == other.worldBox &&
                   cameraTransform == other.cameraTransform;
        }
    };

}  // namespace BECore
