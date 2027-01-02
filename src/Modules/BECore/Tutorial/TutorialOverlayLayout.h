#pragma once

#include <BECore/Math/Rect.h>
#include <BECore/Math/Vec2.h>
#include <BECore/Tutorial/TutorialPlateSide.h>
#include <BECore/Types/Types.h>
#include <cstddef>

namespace BECore {

    /// What the screen over a tutorial step is placed from, everything in output pixels
    struct TutorialOverlayLayoutInput {
        Rect output;
        /// The part of the output the plate stays in
        Rect safe;
        /// Where the target of the step was found, not clipped; empty when it was not
        Optional<Rect> target;
        /// The step writes a target, found or not
        bool targetWritten = false;
        /// A rect the plate does not cover where that can be helped, not clipped
        Optional<Rect> keepClear;
        bool dim = false;
        Vec2 plateSize;
        /// The side of the frame that is tried first
        TutorialPlateSide plateSide = TutorialPlateSide::Below;
        /// Between the target and the frame around it
        float framePadding = 0.0f;
        /// Between the frame and a plate beside it
        float gap = 0.0f;
        /// The length of the arrow and the width of its base
        float arrowSize = 0.0f;
    };

    /**
     * @brief Where the parts of the screen over a tutorial step go
     *
     * A target counts as far as it is on the output; with no area left there it is no target. **Dim:** with a target on the output, the output around its frame; for a step that writes no target, the
     * whole output; for a written target that is not there, nothing, because the player has to find the thing. **Plate:** no larger than the safe rect and inside it. `keepClear` counts as far as it
     * is on the output and gets no padding. With no target the plate is at the bottom centre; when it would cover `keepClear` there, against the first safe edge (below, above, right, left) where it
     * does not, and at the bottom when every edge covers it. With a target it goes on `plateSide` of the frame, or on the first other side (below, above, right, left), where it fits `gap` away. On a
     * side where it would cover `keepClear` it goes `gap` past that rect, still centred on the frame across, and the side fails when it does not fit there. With every side failing, `keepClear` is not
     * looked at and the sides are tried again; with no side even then the plate goes against the safe edge farthest from the centre of the target, where it may cover it. **Arrow:** between the frame
     * and a plate beside it, its tip on the frame; for a plate moved past `keepClear` it is as much longer and crosses that rect. None when the gap has no room for it.
     */
    struct TutorialOverlayLayout {
        static constexpr size_t kMaxDimRects = 4;

        /// The darkened parts of the output; no two overlap
        FixedVector<Rect, kMaxDimRects> dim;
        /// The target with its padding, as far as it is on the output; empty with no target there
        Optional<Rect> frame;
        Rect plate;
        /// The two corners of the base, then the tip
        Optional<Array<Vec2, 3>> arrow;
    };

    /// The layout of a step's screen (`TutorialOverlayLayout`). It allocates nothing
    [[nodiscard]] TutorialOverlayLayout LayOutTutorialOverlay(const TutorialOverlayLayoutInput& input);

}  // namespace BECore
