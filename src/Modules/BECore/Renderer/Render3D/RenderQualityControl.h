#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Renderer/Render3D/RenderQuality.h>

namespace BECore {

    class ControlService;

    /// The answer of `render_quality_state` and `render_quality_set`; `limits` are those drawn with: of `preview` while there is one, else of `level`
    struct RenderQualityAnswer {
        BE_CLASS(RenderQualityAnswer)

        BE_REFLECT_FIELD PoolString _level;
        BE_REFLECT_FIELD PoolString _default;
        BE_REFLECT_FIELD Optional<PoolString> _preview;
        BE_REFLECT_FIELD RenderQualityLimits _limits;
    };

    /// The default level of each platform
    struct RenderQualityPlatformsAnswer {
        BE_CLASS(RenderQualityPlatformsAnswer)

        BE_REFLECT_FIELD PoolString _desktop;
        BE_REFLECT_FIELD PoolString _android;
        BE_REFLECT_FIELD PoolString _ios;
        BE_REFLECT_FIELD PoolString _web;
    };

    /// The answer of `render_quality_preview`
    struct RenderQualityPreviewAnswer : RenderQualityAnswer {
        BE_CLASS(RenderQualityPreviewAnswer)

        BE_REFLECT_FIELD RenderQualityPlatformsAnswer _platforms;
    };

    /**
     * @brief Registers the methods of the control API for the quality level of the 3D picture of @p quality.
     *
     * - `render_quality_state` answers `{"level", "default" (of this platform), "limits": {the fields of RenderQualityLimits}}`; a level is
     *   `low`, `medium` or `high`.
     * - `render_quality_set {"level"}` sets the level and answers the same; a missing or unknown level is `invalid_params` and changes nothing.
     * - `render_quality_preview {"level"?: a level or "off", "platform"?: "desktop" | "android" | "ios" | "web"}` sets or ends the preview
     *   (RenderQuality::SetPreview) and answers RenderQualityPreviewAnswer. A platform previews its default level; neither member reads; both,
     *   or an unknown value, are `invalid_params` and change nothing.
     *
     * @p quality must outlive the registration (CoreManager registers its own). Registering twice replaces the handlers.
     */
    void RegisterRenderQualityControl(ControlService& service, RenderQuality& quality);

}  // namespace BECore
