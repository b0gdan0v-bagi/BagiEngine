#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Scene/SceneControl.h>
#include <BECore/Types/Types.h>
#include <cstdint>

namespace BECore {

    class FrameStatsCollector;
    class RenderQuality;

    /// What a frame or one pass of it asked the device for
    struct FrameCostNumbersAnswer {
        BE_CLASS(FrameCostNumbersAnswer)

        BE_REFLECT_FIELD uint64_t triangles = 0;
        BE_REFLECT_FIELD uint32_t drawCalls = 0;
    };

    /// The `passes` of `frame_costs`
    struct FrameCostPassesAnswer {
        BE_CLASS(FrameCostPassesAnswer)

        BE_REFLECT_FIELD FrameCostNumbersAnswer main;
        BE_REFLECT_FIELD FrameCostNumbersAnswer shadow;
    };

    /// One row of the `sources` of `frame_costs`
    struct FrameCostSourceAnswer {
        BE_CLASS(FrameCostSourceAnswer)

        BE_REFLECT_FIELD PoolString kind;
        BE_REFLECT_FIELD String name;
        BE_REFLECT_FIELD String node;
        BE_REFLECT_FIELD Optional<String> model;
        BE_REFLECT_FIELD uint32_t instances = 0;
        BE_REFLECT_FIELD Optional<uint32_t> levels;
        BE_REFLECT_FIELD uint64_t triangles = 0;
        BE_REFLECT_FIELD uint32_t drawCalls = 0;
        BE_REFLECT_FIELD uint64_t shadowTriangles = 0;
        BE_REFLECT_FIELD uint32_t shadowDrawCalls = 0;
    };

    /// The answer of `frame_costs`
    struct FrameCostsAnswer {
        BE_CLASS(FrameCostsAnswer)

        BE_REFLECT_FIELD bool drawn = false;
        BE_REFLECT_FIELD Optional<String> note;
        BE_REFLECT_FIELD PoolString scene;
        BE_REFLECT_FIELD PoolString quality;
        BE_REFLECT_FIELD FrameCostNumbersAnswer frame;
        BE_REFLECT_FIELD FrameCostPassesAnswer passes;
        BE_REFLECT_FIELD Vector<FrameCostSourceAnswer> sources;
        BE_REFLECT_FIELD uint32_t total = 0;
        BE_REFLECT_FIELD Optional<bool> truncated;
    };

    /**
     * @brief Registers the control API method `frame_costs`: the cost of one drawn frame of the active scene by source (FrameCosts).
     *
     * `{"limit"?: 1 to 100, default 10, "sort"?: "triangles" (default) | "drawCalls"}` waits one frame and answers FrameCostsAnswer: the
     * heaviest sources first, by the lit pass and the shadow map together. `total` counts the sources before the limit. `frame` is what
     * @p frames counted for the whole frame, `passes` the two passes the sources are part of. A frame that drew no 3D answers `drawn` false
     * with a `note`, not an error; without an active scene the error is `no_scene`.
     *
     * @p quality and @p frames must outlive the registration. Registering twice replaces the handler.
     */
    void RegisterFrameCostControl(ControlService& service, SceneProvider activeScene, const RenderQuality& quality, const FrameStatsCollector& frames);

}  // namespace BECore
