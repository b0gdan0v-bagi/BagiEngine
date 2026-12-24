#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/PoolString/StaticPoolString.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Scene/IComponent.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/MoveOnlyFunction.h>
#include <Stress/RampController.h>
#include <Stress/StressNames.h>
#include <Stress/StressRecorder.h>
#include <cstddef>
#include <cstdint>
#include <utility>

namespace BECore::SceneEvents {
    struct SceneUpdateEvent;
}

namespace BECore::Stress {

    class StressContext;

    /**
     * @brief The measurement of a run: sits on the node `Run` of every scene, counts frames and, when the command line asks for a measuring run,
     *        records them, prints one JSON line and quits.
     *
     * Every frame it sets the named counter `Stress objects` to the count of the state (the control smoke and the overlay read it). It measures
     * only with `--stress-frames` (the fixed mode, below) or `--stress-ramp`; a plain run just shows the scene.
     *
     * **Fixed mode.** A sample is the `FrameStats` of the last finished frame, which this update (inside the next frame) reads once per new frame
     * id, with the physics this component read in the update of that frame. The frame that notices a change of `StressState::Version()` builds the
     * new nodes, so it and the next `warmup` frames are skipped; while `StressContext::IsReadyToMeasure()` is false the warm-up stays ahead. After
     * `frames` samples the line (`FormatJsonLine`) goes to the sink and `ApplicationEvents::QuitEvent` is emitted, once.
     *
     * **Ramp mode** (`--stress-ramp`, which wins over `--stress-frames`). Each new frame's sample goes to the `RampController`, and the count it
     * answers is set into the state; its settle frames cover the frame that builds the new count. A frame of a scene that is not ready to measure
     * is not fed, so it counts for neither a step nor `kMaxRampFrames`. When it is done (or aborted) the line
     * (`FormatRampLine`) goes out and the application is asked to quit, once. Both modes: `CLAUDE.md`, "Fixed mode" and "Ramp mode".
     *
     * A measuring run of a scene in 3D (IsLoadIn3D) on a renderer without 3D draws nothing, so it logs one error and quits without a line.
     *
     * A browser's page has nothing to quit to: wherever the above says quit, it goes on running and shows the line (or the reason) over the page.
     */
    class StressRunComponent : public IComponent {
        BE_CLASS(StressRunComponent, CATEGORY = logic)
    public:
        /// Where the JSON line goes: a line without its newline
        using LineSink = MoveOnlyFunction<void(const String&)>;

        StressRunComponent() = default;
        ~StressRunComponent() override = default;
        bool HasOnDraw() const override {
            return false;
        }

        void OnAttached() override;

        /// Sends the line to @p sink instead of stdout (tests); an empty sink puts it back
        void SetLineSink(LineSink sink) {
            _sink = std::move(sink);
        }

        /// The run is over: its line printed, or refused
        bool IsDone() const {
            return _done;
        }

        /// The measured frames recorded so far
        size_t GetRecordedCount() const {
            return _recorder.Size();
        }

    private:
        void OnUpdate(const SceneEvents::SceneUpdateEvent& event);

        /// `--stress-no-batching`: turns the batcher of the renderer off once, as soon as there is a renderer
        void ApplyBatchingChoice(const StressSettings& settings);

        /// Ends a run that would measure a 3D scene which draws nothing; true when it did
        bool RefuseWithout3D(const StressContext& stress);

        /// The sample of the last finished frame when it is one to measure and this component has not looked at it yet; every update calls it once
        Optional<StressSample> TakeNewSample();
        /// What the physics of the active scene did in the running frame so far
        PhysicsNumbers ReadPhysics();
        /// The threads of the physics world of this scene, 0 without one
        uint32_t GetPhysicsThreads() const;
        void UpdateFixed(const StressContext& stress);
        void UpdateRamp(StressContext& stress);
        /// Prints the line of the run and ends it
        void FinishFixed(const StressContext& stress);
        void FinishRamp(const StressContext& stress);
        void Print(const String& line) const;
        /// Asks the application to quit; a page shows @p result instead
        static void EndRun(StringView result);
        static bool IsManualClock();
        static RunTarget TargetOf(const StressContext& stress);

        PoolString _counterName = StressNames::objectsCounter;
        StressRecorder _recorder;
        Optional<RampController> _ramp;  // made at the first update of a ramp run
        LineSink _sink;
        uint64_t _seenVersion = 0;    // the StressState version of the last update; 0 is never a version
        uint64_t _firstMeasured = 0;  // the first frame id a sample is taken of
        uint64_t _lastTaken = 0;      // the frame id of the last sample seen (taken or skipped), so a frame is judged once
        PhysicsNumbers _physics;      // read in the last update, so of the frame whose FrameStats the next one sees
        uint64_t _seenSteps = 0;      // PhysicsWorld2D::GetStepCount() at that read
        bool _batchingOff = false;    // ApplyBatchingChoice has switched the batcher off
        bool _done = false;
    };

}  // namespace BECore::Stress
