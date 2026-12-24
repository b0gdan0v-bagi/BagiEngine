#pragma once

#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <EASTL/array.h>
#include <Stress/StressRecorder.h>
#include <cstdint>

namespace BECore::Stress {

    /// The count the ramp starts at (the app shows it from its first frame: `StressGame` puts it into the state)
    inline constexpr uint32_t kRampStart = 100;
    /// A step is this many frames that are thrown away (the nodes, textures and glyphs of the new count are built in them) ...
    inline constexpr uint32_t kSettleFrames = 10;
    /// ... and then this many frames that are measured
    inline constexpr uint32_t kMeasureFrames = 30;
    /// While a step passes the count grows by this factor (and at least by 1)
    inline constexpr double kRampGrowth = 1.5;
    /// The bisection stops when the bracket is no wider than this part of the last passing count (and no narrower than 1)
    inline constexpr double kRampPrecision = 0.02;
    /// The part of the measured frames that must fit the budget: the 95th percentile, nearest rank (of 30 frames the 29th: one slow frame is forgiven, two are not)
    inline constexpr double kRampPercentile = 0.95;
    /// How many times the final re-measure may fail and step the result down before the ramp gives up on verifying it
    inline constexpr uint32_t kMaxStepDowns = 3;
    /// The ramp ends after this many frames whatever it is doing, so a stuck run cannot hang a benchmark
    inline constexpr uint32_t kMaxRampFrames = 20000;

    /// Where the search is: growing by a factor, bisecting the bracket, re-measuring the result, finished
    CORE_ENUM(RampPhase, uint8_t, Growing, Bisecting, Verifying, Done)

    /// What the app must show after a frame
    struct RampNext {
        uint32_t count = 0;  // the count to show from now on (the same as before while a step is still running)
        bool done = false;   // the ramp is over: GetResult() has the answer
    };

    /// The base: the means over the measured frames of a step that passed at `objectsAt60fps` (a count published unverified after the
    /// step-downs: of the step that failed it); zeros when that is 0
    struct RampResult : SampleMeans {
        uint32_t objectsAt60fps = 0;  // the largest count whose frames fit the budget, whatever the budget; 0 when even kRampStart does not
        bool capped = false;          // kMaxCount fit: the machine is faster than the app can ask
        bool aborted = false;         // kMaxRampFrames went first: objectsAt60fps is the best count found so far
        bool verified = false;        // the count passed its own re-measure at the end
        uint32_t steps = 0;           // how many steps (settle + measure) ran
        uint32_t frames = 0;          // how many frames the ramp took
    };

    /**
     * @brief The search for the largest count whose frames fit the budget ("objects at 60 fps" with the default budget). Pure: no clock, no scene; the caller feeds it
     *        the sample of every frame and shows the count it returns.
     *
     * The algorithm, exactly (the constants above):
     * 1. Start at `kRampStart`. A **step** is `kSettleFrames` discarded frames, then `kMeasureFrames` measured; it **passes** when the
     *    `kRampPercentile` of the measured frames (nearest rank, the function the recorder uses) is at most the budget. The p95 and not
     *    one frame: one slow frame (the OS, a glyph page) must not end the ramp; and not the mean: a 60 fps game loses its frame to the tail.
     * 2. While a step passes the count grows by `kRampGrowth` (at least +1). A pass at `kMaxCount` ends the ramp with `capped`.
     * 3. At the first failure with a passing count `lo` behind it (`hi` the failing one) the ramp **bisects**: it measures `lo + (hi - lo) / 2` and
     *    that becomes the new `lo` when it passes and the new `hi` when it fails, until `hi - lo <= max(1, lo * kRampPrecision)`. A failure at
     *    `kRampStart` ends the ramp with 0.
     * 4. The result is `lo`, **measured once more** at the end: noise must not publish a count the frame does not hold. A candidate that fails its
     *    re-measure steps down by `max(1, lo * kRampPrecision)` (one resolution of the search) and is measured again, at most `kMaxStepDowns` times;
     *    when the last one fails too it is published with `verified` false.
     * 5. After `kMaxRampFrames` frames the ramp ends with `aborted`, publishing the best passing count seen.
     *
     * Every count it returns is in `1..kMaxCount`.
     */
    class RampController {
    public:
        /// @p budgetMs is the frame time a step must keep, @p maxFrames the abort limit (a test lowers it)
        RampController(StressMeasure measure, double budgetMs, uint32_t maxFrames = kMaxRampFrames);

        /// The count to show before the first frame
        uint32_t GetCount() const {
            return _count;
        }

        /// Feeds the sample of the frame that was just shown with GetCount(); `StressMeasure` picks the time the budget holds. Allocates nothing
        RampNext OnFrame(const StressSample& sample);

        bool IsDone() const {
            return _phase == RampPhase::Done;
        }
        const RampResult& GetResult() const {
            return _result;
        }
        StressMeasure GetMeasure() const {
            return _measure;
        }

    private:
        /// A step has just ended: moves on according to its verdict
        void OnStepEnd(bool passed);
        /// The step that just ended passed: its count is the new `_lo`
        void RaiseLo();
        /// Looks at the bracket (`_lo`, `_hi`): measures its middle, or starts verifying `_lo` when it is narrow enough
        void Narrow();
        void Finish(uint32_t count, bool verified, const SampleMeans& means);
        /// Shows @p count from the next frame and starts its settle frames
        void Show(uint32_t count);

        StressMeasure _measure;
        double _budgetMs;
        uint32_t _maxFrames;
        RampPhase _phase = RampPhase::Growing;
        uint32_t _count = kRampStart;
        uint32_t _lo = 0;  // the largest count that passed, 0 for none
        uint32_t _hi = 0;  // the smallest count that failed after a pass, 0 for none
        uint32_t _stepDown = 1;
        uint32_t _stepDowns = 0;
        uint32_t _settleLeft = kSettleFrames;
        uint32_t _measured = 0;
        Array<double, kMeasureFrames> _window{};
        SampleSum _stepSum;      // of the measured frames of the running step
        SampleMeans _stepMeans;  // of the last full step
        SampleMeans _loMeans;    // of the step that passed at `_lo`: an abort publishes `_lo` after other steps, a failed one of `_lo` among them
        RampResult _result;
    };

    /// The run the line describes
    struct RampRunContext {
        StressScene scene = StressScene::Sprites;
        bool interleave = false;
        uint32_t atlases = 0;
        bool manualClock = false;
        bool allocTracking = false;
        uint32_t physicsThreads = 0;  // as StressRunContext
        double budgetMs = kDefaultRampBudgetMs;
        StressLoad load;
        RunTarget target;
    };

    /**
     * @brief The one JSON line of a ramp, no newline, keys sorted (listed in `CLAUDE.md`, "Ramp mode").
     */
    String FormatRampLine(const RampResult& result, StressMeasure measure, const RampRunContext& context);

}  // namespace BECore::Stress
