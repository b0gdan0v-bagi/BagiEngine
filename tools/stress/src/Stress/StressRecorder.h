#pragma once

#include <BECore/Profiler/FrameStats/FrameStatsCollector.h>
#include <BECore/Renderer/GeometryDetail.h>
#include <BECore/Types/Types.h>
#include <Stress/StressSettings.h>
#include <cstddef>
#include <cstdint>

namespace BECore::Stress {

    /// Where the time of a frame went, in milliseconds: the stages of one frame, or a statistic of each over many
    struct StageTimes {
        double updateMs = 0.0;
        double drawMs = 0.0;    // the SceneDraw stage without the submissions inside it
        double submitMs = 0.0;  // the batcher's submissions to the backend
        double presentMs = 0.0;
        double waitMs = 0.0;  // the backend's wait for the GPU and the swapchain
        double gpuMs = 0.0;   // 0: no value (the backend measures none, or has none for this frame), so no statistic counts it
    };

    /// What the physics of a frame did, or a statistic of each over many; all 0 in a scene without a physics world
    struct PhysicsNumbers {
        double stepMs = 0.0;       // Box2D's time of the last step; 0: no value (the frame stepped nothing), so no statistic counts it
        double contacts = 0.0;     // as PhysicsSimulationReport counts them
        double awakeBodies = 0.0;  // the balls and the kinematic box of the scene `physics`; its static body is never awake
    };

    /// What one measured frame cost (a `FrameStats` of the collector, reduced to what the JSON line reports)
    struct StressSample : StageTimes {
        double cpuMs = 0.0;    // from BeginFrame to EndFrame
        double workMs = 0.0;   // cpuMs without Present and Wait: headless the present is the software renderer's copy, in a window the two wait for the display
        double frameMs = 0.0;  // end to end, from the end of the frame before (on a manual clock it includes the idle between steps)
        uint32_t drawCalls = 0;
        uint64_t primitives = 0;  // what the renderer was asked to draw, whether or not it batched
        uint64_t triangles = 0;
        uint32_t culledInstances = 0;  // mesh instances left out of the picture, and out of the shadow map
        uint32_t culledShadowInstances = 0;
        uint32_t localLights = 0;  // the three counters of the local lights (RenderCounters)
        uint32_t droppedLights = 0;
        uint32_t lightLimitedInstances = 0;
        uint32_t textureSwitches = 0;
        Array<uint32_t, kBatchBreakCount> batchBreaks{};  // by BatchBreak
        uint64_t geometryUploadBytes = 0;
        uint64_t textureUploadBytes = 0;
        uint64_t allocCount = 0;  // without the driver's; 0 without ENGINE_PROFILER_ALLOC
        uint64_t allocBytes = 0;
        uint64_t driverAllocCount = 0;
        PhysicsNumbers physics;  // not in the FrameStats: whoever takes the sample reads it in the frame it measures
    };

    /// What both lines report as a mean per frame
    struct SampleMeans {
        StageTimes stages;
        PhysicsNumbers physics;
    };

    /// The means of the samples added so far, `gpuMs` and `stepMs` over those that have one; allocates nothing
    class SampleSum {
    public:
        void Add(const StressSample& sample);
        /// 0 for a quantity without a sample
        SampleMeans Mean() const;

    private:
        SampleMeans _sum;
        uint32_t _frames = 0;
        uint32_t _gpuFrames = 0;
        uint32_t _stepFrames = 0;
    };

    /// The sample of @p stats; `workMs` is `cpuMs` minus the Present and Wait stages and `drawMs` is SceneDraw minus Submit, neither below 0
    StressSample SampleOf(const FrameStats& stats);

    /**
     * @brief The nearest-rank percentile of values sorted ascending: `sorted[ceil(fraction * n) - 1]`, the smallest value that at least
     *        @p fraction of the values are not above. One value is every percentile, so no percentile is ever invented between two frames
     *        (a linear interpolation would report a frame time no frame had). 0 for no values. The product is nudged down by a part in a
     *        billion so that 0.5 * 100 is rank 50, not 51, whatever the rounding of the product.
     *
     * The recorder (p50, p99) and the ramp's step verdict (p95 of its measured frames) both use this one function.
     */
    double NearestRank(Span<const double> sorted, double fraction);

    /// What a run measured: percentiles of the times and means
    struct StressSummary {
        uint32_t frames = 0;
        double frameMsP50 = 0.0;
        double frameMsP99 = 0.0;
        double cpuMsP50 = 0.0;
        double cpuMsP99 = 0.0;
        double workMsP50 = 0.0;
        double workMsP99 = 0.0;
        double workMsMax = 0.0;
        double cpuMs = 0.0;  // the means from here on
        double workMs = 0.0;
        double drawCalls = 0.0;
        double primitives = 0.0;
        double triangles = 0.0;
        double culledInstances = 0.0;
        double culledShadowInstances = 0.0;
        double localLights = 0.0;
        double droppedLights = 0.0;
        double lightLimitedInstances = 0.0;
        double textureSwitches = 0.0;
        Array<double, kBatchBreakCount> batchBreaks{};  // by BatchBreak
        double geometryUploadBytes = 0.0;
        double textureUploadBytes = 0.0;
        double allocsPerFrame = 0.0;
        double allocBytesPerFrame = 0.0;
        double driverAllocsPerFrame = 0.0;
        StageTimes stages;     // means
        StageTimes stagesP50;  // medians, `gpuMs` of the frames that have one
        double gpuMsP99 = 0.0;
        PhysicsNumbers physics;  // means
        double stepMsP50 = 0.0;  // of the frames that have a step time
    };

    /**
     * @brief Keeps the samples of the measured frames in a buffer of a fixed capacity and summarizes them.
     *
     * `Reserve(frames)` when the run starts; `Add` after that allocates nothing, and a sample past the capacity is ignored (never grown: a
     * measurement must not allocate in the frames it measures). Pure: no clock, no scene.
     */
    class StressRecorder {
    public:
        /// Empties the recorder and makes room for @p frames samples
        void Reserve(uint32_t frames);
        /// False (and nothing kept) when the recorder is full
        bool Add(const StressSample& sample);

        size_t Size() const {
            return _samples.size();
        }
        /// How many samples it takes: what `Reserve` was given
        size_t Capacity() const {
            return _limit;
        }

        StressSummary Summarize() const;

    private:
        Vector<StressSample> _samples;
        size_t _limit = 0;
    };

    /// What a run measured on, for the line of either mode
    struct RunTarget {
        StringView backend;    // BackendNameOf
        StringView platform;   // SDL_GetPlatform()
        bool shadow = false;   // the run drew a shadow map (a scene in 3D, IsLoadIn3D, unless `--stress-no-shadow`)
        bool culling = false;  // the run left out what is out of view (those scenes unless `--stress-no-culling`)
        bool lod = false;      // the crowd's figure has levels of detail (`--stress-lod`)
        String post;           // the steps of the post chain the run drew through (ToFlagValue(StressPost)); `none` for a scene without 3D
        // The quality of `--stress-ao` (ToFlagValue); `none` without it and for a scene without 3D
        StringView ambientOcclusion;
        uint32_t outputWidth = 0;  // the renderer's output in pixels: a post step costs per pixel, so a time says little without it
        uint32_t outputHeight = 0;
    };

    /**
     * @brief The `--backend` spelling of a renderer (`webgl2` or `webgpu` for the browser's, which no `--backend` names): @p rendererType is the
     *        type name of its class and @p detail tells the two forms of SDLRendererBackend apart (Reduced is the software one). A
     *        renderer the app does not know keeps @p rendererType.
     */
    StringView BackendNameOf(StringView rendererType, GeometryDetail detail);

    /// The run the line describes (what the summary alone does not say)
    struct StressRunContext {
        StressScene scene = StressScene::Sprites;
        uint32_t count = 0;
        uint32_t warmup = 0;
        bool interleave = false;
        uint32_t atlases = 0;
        bool batching = true;      // the renderer batched 2D quads during the run
        bool manualClock = false;  // `frameMs` of a manual-clock run includes the idle between steps: it is reported, nothing gates on it
        bool allocTracking = false;
        uint32_t physicsThreads = 0;  // what the physics world of the shown scene ran with, 0 without one; `load` holds what was asked
        StressLoad load;
        RunTarget target;
    };

    /// A number as a plain decimal (`12.3457`, never `1e-05`, `nan` or `inf`: a value that is not finite is 0)
    String FormatNumber(double value);

    /**
     * @brief Writes the one-level JSON object of a run's line: the members in the order they are added, so a caller adds them sorted by key.
     *        Not a JSON library: the keys and the texts are plain words (the app's, a type name, SDL's platform), written as they are, with no escaping.
     */
    class JsonLineWriter {
    public:
        /// A line of up to @p capacity characters is written without growing the string
        explicit JsonLineWriter(size_t capacity);

        /// @p value as `FormatNumber` writes it
        void AddNumber(StringView key, double value);
        void AddInteger(StringView key, uint32_t value);
        void AddBool(StringView key, bool value);
        void AddText(StringView key, StringView value);

        /// Closes the object and hands the line over, no newline; the writer is spent
        String Finish();

    private:
        /// The separator and the key; the value follows
        void AddKey(StringView key);

        String _line;
    };

    /**
     * @brief The one JSON line of a fixed run, no newline: the keys sorted (as `headless_frames.py` writes with `sort_keys`), numbers as plain
     *        decimals; the keys are listed in `CLAUDE.md`, "Fixed mode".
     */
    String FormatJsonLine(const StressSummary& summary, const StressRunContext& context);

}  // namespace BECore::Stress
