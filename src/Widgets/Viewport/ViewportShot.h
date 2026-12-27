#pragma once

#include <BECore/Control/ControlTypes.h>
#include <BECore/Control/JsonView.h>
#include <BECore/Math/Rect.h>
#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/RefCounted/RefCounted.h>
#include <BECore/Renderer/IRenderer.h>
#include <BECore/Scene/Spatial/SpatialFraming.h>
#include <BECore/Types/Types.h>
#include <expected>

namespace BECore {

    class IViewportToolbar;
    class ViewportCaptureSlot;

    /// What happened to the capture a call asked for, filled by the Viewport's slot and read when the call's frame ends; shared, because the widget may die first
    struct ViewportCaptureOutcome : RefCounted {
        /// The renderer's answer, once it came
        Optional<CaptureResult> result;
        /// Why the Viewport dropped the request without a pass
        Optional<String> refusal;
        /// The camera a 3D shot was drawn through
        Optional<Camera3D> camera;
    };

    /// A picture that is not the Viewport's own: another camera, or without the screen UI. Values alone, so a scene may be replaced while it waits
    struct ViewportShot {
        struct Look {
            Vec3 position;
            Vec3 target;
        };

        Optional<Look> look;   ///< the camera the call named
        FramingBounds bounds;  ///< of the 3D node to frame; empty without one
        FramingView view = FramingView::Corner;
        Optional<Rect> frame2D;  ///< the box of the 2D node to frame, in scene units
        bool hideUI = false;
        IntrusivePtr<ViewportCaptureOutcome> outcome;

        [[nodiscard]] bool Is3D() const {
            return look.has_value() || !bounds.IsEmpty();
        }
    };

    /// The shot `position`, `target`, `node`, `view` and `ui` of @p params ask for, read against the active scene; empty when they ask for the Viewport's own picture
    [[nodiscard]] std::expected<Optional<ViewportShot>, ControlError> ReadViewportShot(JsonView params);

    /// The camera of a 3D @p shot for a picture of @p aspect; @p base gives the lens and the planes
    [[nodiscard]] Camera3D MakeShotCamera(const ViewportShot& shot, const Camera3D& base, float aspect);

    /// What the Viewport's own pass would draw with, which a shot keeps
    struct ViewportShotPass {
        uint32_t width = 0;
        uint32_t height = 0;
        Color clearColor;
        Rect safeArea;
        Optional<bool> touchDevice;
        bool editingScenes = false;
    };

    /**
     * @brief Draws the shot @p slot holds into a target of its own and asks @p renderer for it; no shot, nothing
     *
     * Call it before the Viewport's own pass, which then leaves the layouts, the pointer's view and the picture's history as of the screen. Every override is cleared when it returns.
     */
    void DrawViewportShot(IRenderer& renderer, ViewportCaptureSlot& slot, const IViewportToolbar& toolbar, const ViewportShotPass& pass);

}  // namespace BECore
