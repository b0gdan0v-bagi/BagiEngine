#pragma once

#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>

namespace BECore {

    /// What the offset of a UIScrollModel is doing: at rest, held by a drag, flung, springing back to an end it is past, on the way to a snap point after a release, or gliding to the target of the
    /// wheel or `AnimateTo`
    CORE_ENUM(UIScrollPhase, uint8_t, Idle, Dragging, Fling, Spring, Settle, Glide)

    /**
     * @brief How the offset of a scroll view moves along its one axis: a drag that resists past an end, a fling, a bounce, the wheel and snapping. Pure: no element, renderer or clock.
     *
     * The offset is the distance scrolled from the start of the content and the range at rest is [0, GetMaxOffset()]. The owner names the range (`SetExtents`), turns input into the calls below and
     * the time of each frame into `Advance`. Every motion is computed in closed form, so it ends where it ends whatever the frame rate. A non-finite number is taken as `UIBounds::Bound` takes it.
     * Allocates nothing.
     *
     * `snapPoints` are offsets to come to rest at; they are cut to the range, and both ends of the range are points too. An empty span: no snapping.
     */
    class UIScrollModel {
    public:
        static constexpr float kFlingDecay = 3.0f;          ///< 1/s: a fling loses speed by exp(-kFlingDecay * seconds), so it travels velocity / kFlingDecay
        static constexpr float kMinFlingVelocity = 60.0f;   ///< units/s: a slower release flings nothing
        static constexpr float kMaxVelocity = 8000.0f;      ///< units/s: the cap of a release, which also bounds how far a bounce goes
        static constexpr float kStopVelocity = 15.0f;       ///< units/s: a fling or a bounce slower than this is at rest
        static constexpr float kStopDistance = 0.5f;        ///< units: this near a target is at the target
        static constexpr float kSpringRate = 14.0f;         ///< 1/s: the critically damped spring that brings the offset back past an end
        static constexpr float kGlideRate = 15.0f;          ///< 1/s: how fast a wheel step, `AnimateTo` and a snap with no speed close in on their target
        static constexpr float kRubberBand = 0.55f;         ///< how freely a drag goes past an end: 0 not at all; the resisted distance stays under the view's length
        static constexpr float kVelocityWindow = 0.1f;      ///< seconds of a drag its release speed is taken from, so a finger held still this long releases with none
        static constexpr float kWheelStep = 60.0f;          ///< units of one wheel notch with no snap points
        static constexpr float kMaxAdvanceSeconds = 10.0f;  ///< the most one `Advance` moves over: past it every motion has ended

        [[nodiscard]] float GetOffset() const {
            return _offset;
        }

        /// Units per second: of the drag as sampled by `Advance`, or of the motion
        [[nodiscard]] float GetVelocity() const {
            return _velocity;
        }

        [[nodiscard]] float GetMaxOffset() const {
            return _maxOffset;
        }

        [[nodiscard]] bool IsDragging() const {
            return _phase == UIScrollPhase::Dragging;
        }

        /// It moves by itself: it is neither at rest nor held by a drag
        [[nodiscard]] bool IsMoving() const {
            return _phase != UIScrollPhase::Idle && _phase != UIScrollPhase::Dragging;
        }

        /// It moves on after a release (a fling, a bounce, the way to a snap point): a press that stops it is no click
        [[nodiscard]] bool IsCoasting() const {
            return _phase == UIScrollPhase::Fling || _phase == UIScrollPhase::Spring || _phase == UIScrollPhase::Settle;
        }

        /// The range of the offset is [0, @p maxOffset] in a view of length @p viewExtent. The offset stays: `Advance` brings one that is at rest outside back in
        void SetExtents(float maxOffset, float viewExtent);

        /// Rests at @p offset at once, cut to the range; ends a drag and a motion
        void Jump(float offset);

        /// Moves smoothly to @p offset, cut to the range; ends a drag
        void AnimateTo(float offset);

        /// Ends a drag or a motion where it is, also outside the range
        void Stop();

        /// Ends a glide at its target; a drag and any other motion go on
        void FinishGlide();

        /// Holds the offset where it is, ending a motion; `Drag` moves it
        void BeginDrag();

        /// Moves the offset of a drag by @p delta; past an end it follows less and less. Nothing without `BeginDrag`
        void Drag(float delta);

        /// Lets go of a drag: springs back from past an end, else goes on to the snap point nearest to where a fling would end, else flings. Nothing without `BeginDrag`
        void EndDrag(Span<const float> snapPoints);

        /**
         * @brief The wheel turned by @p notches, positive towards the end of the content: glides to a target that further notches move on, cut to the range.
         *
         * A notch is kWheelStep units, or with snap points the next one in that direction; parts of a notch add up to it. Nothing during a drag
         */
        void Wheel(float notches, Span<const float> snapPoints);

        /// Whether `Wheel` in the direction of @p notches has somewhere left to go
        [[nodiscard]] bool CanWheel(float notches) const;

        /// Moves over @p seconds. @return true while it moves or is dragged
        bool Advance(float seconds);

    private:
        /// What the offset changed by over one `Advance` of a drag
        struct Sample {
            float seconds = 0.0f;
            float distance = 0.0f;
        };

        static constexpr size_t kSampleCount = 32;

        [[nodiscard]] float Cut(float offset) const;
        /// The offset shown for a finger @p raw units from the start: past an end it is resisted
        [[nodiscard]] float Resist(float raw) const;
        /// The finger position that `Resist` shows as @p offset
        [[nodiscard]] float Unresist(float offset) const;
        void Rest(float offset);
        void Approach(UIScrollPhase phase, float target, float rate);
        void Coast(float seconds);
        void Bounce(float seconds);
        void StartSpring(bool toStart);
        void TakeSample(float seconds);

        float _offset = 0.0f;
        float _velocity = 0.0f;
        float _maxOffset = 0.0f;
        float _viewExtent = 0.0f;
        float _target = 0.0f;  ///< Settle and Glide
        float _rate = 0.0f;    ///< Settle and Glide
        UIScrollPhase _phase = UIScrollPhase::Idle;
        bool _springToStart = false;
        float _raw = 0.0f;      ///< of a drag: the offset as if nothing resisted it
        float _sampled = 0.0f;  ///< of a drag: the offset at the last sample
        float _notches = 0.0f;  ///< the part of a wheel notch that has not made a snap step yet
        Array<Sample, kSampleCount> _samples{};
        size_t _samplesTaken = 0;
    };

}  // namespace BECore
