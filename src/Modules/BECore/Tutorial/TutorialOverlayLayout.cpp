#include "TutorialOverlayLayout.h"

namespace BECore {

    namespace {

        /// What a sum of floats may lose, in pixels: a gap as long as the arrow is room for it
        constexpr float kRoundingSlack = 0.01f;

        float RightOf(const Rect& rect) {
            return rect.x + rect.w;
        }

        float BottomOf(const Rect& rect) {
            return rect.y + rect.h;
        }

        Vec2 CentreOf(const Rect& rect) {
            return {rect.x + rect.w * 0.5f, rect.y + rect.h * 0.5f};
        }

        /// The part of @p rect inside @p bounds; empty with no area there
        Optional<Rect> Clip(const Rect& rect, const Rect& bounds) {
            const Rect part = rect.Intersection(bounds);
            if (!(part.w > 0.0f && part.h > 0.0f)) {
                return {};
            }
            return part;
        }

        /// Whether @p plate and the rect to keep clear share an area
        bool Covers(const Rect& plate, const Optional<Rect>& keepClear) {
            return keepClear.has_value() && Clip(plate, *keepClear).has_value();
        }

        /// Where a span of @p length starts when it is centred on @p centre and kept inside [begin, end], which is not shorter
        float CentreWithin(float centre, float length, float begin, float end) {
            return std::max(begin, std::min(centre - length * 0.5f, end - length));
        }

        /// The plate against the edge of @p safe on its side @p edge, in the middle of it
        Rect PlaceAtEdge(TutorialPlateSide edge, const Vec2& size, const Rect& safe) {
            const Vec2 centre = CentreOf(safe);
            Rect plate{CentreWithin(centre.x, size.x, safe.x, RightOf(safe)), CentreWithin(centre.y, size.y, safe.y, BottomOf(safe)), size.x, size.y};
            switch (edge) {
                case TutorialPlateSide::Below:
                    plate.y = BottomOf(safe) - size.y;
                    break;
                case TutorialPlateSide::Above:
                    plate.y = safe.y;
                    break;
                case TutorialPlateSide::Right:
                    plate.x = RightOf(safe) - size.x;
                    break;
                case TutorialPlateSide::Left:
                    plate.x = safe.x;
                    break;
            }
            return plate;
        }

        TutorialPlateSide FindFarthestEdge(const Vec2& point, const Rect& safe) {
            const Array<float, 4> distances{BottomOf(safe) - point.y, point.y - safe.y, RightOf(safe) - point.x, point.x - safe.x};
            const auto farthest = std::max_element(distances.begin(), distances.end());
            return static_cast<TutorialPlateSide>(farthest - distances.begin());
        }

        /// The plate on @p side of the frame, centred on it as far as the safe rect lets it; empty when it does not fit there
        Optional<Rect> PlaceBeside(TutorialPlateSide side, const Rect& frame, const Vec2& size, const Rect& safe, float gap) {
            const Vec2 centre = CentreOf(frame);
            Rect plate{CentreWithin(centre.x, size.x, safe.x, RightOf(safe)), CentreWithin(centre.y, size.y, safe.y, BottomOf(safe)), size.x, size.y};
            bool fits = false;
            // Only the axis away from the frame is looked at: along the other one the plate was just put inside
            switch (side) {
                case TutorialPlateSide::Below:
                    plate.y = std::max(BottomOf(frame) + gap, safe.y);
                    fits = BottomOf(plate) <= BottomOf(safe);
                    break;
                case TutorialPlateSide::Above:
                    plate.y = std::min(frame.y - gap, BottomOf(safe)) - size.y;
                    fits = plate.y >= safe.y;
                    break;
                case TutorialPlateSide::Right:
                    plate.x = std::max(RightOf(frame) + gap, safe.x);
                    fits = RightOf(plate) <= RightOf(safe);
                    break;
                case TutorialPlateSide::Left:
                    plate.x = std::min(frame.x - gap, RightOf(safe)) - size.x;
                    fits = plate.x >= safe.x;
                    break;
            }
            if (!fits) {
                return {};
            }
            return plate;
        }

        /// The arrow between the frame and a plate on its side @p side, @p width across its base and @p length from there to the tip
        Optional<Array<Vec2, 3>> MakeArrow(TutorialPlateSide side, const Rect& frame, const Rect& plate, float width, float length) {
            if (!(width > 0.0f)) {
                return {};
            }
            const bool upright = side == TutorialPlateSide::Below || side == TutorialPlateSide::Above;
            const bool after = side == TutorialPlateSide::Below || side == TutorialPlateSide::Right;
            const float frameEdge = upright ? (after ? BottomOf(frame) : frame.y) : (after ? RightOf(frame) : frame.x);
            const float plateEdge = upright ? (after ? plate.y : BottomOf(plate)) : (after ? plate.x : RightOf(plate));
            const float direction = after ? 1.0f : -1.0f;
            if ((plateEdge - frameEdge) * direction < length - kRoundingSlack) {
                return {};
            }
            // Across: the tip is on the frame and the base no further out than the plate reaches
            const float half = width * 0.5f;
            const float low = upright ? std::max(frame.x, plate.x + half) : std::max(frame.y, plate.y + half);
            const float high = upright ? std::min(RightOf(frame), RightOf(plate) - half) : std::min(BottomOf(frame), BottomOf(plate) - half);
            if (low > high) {
                return {};
            }
            const Vec2 centre = CentreOf(frame);
            const float across = std::clamp(upright ? centre.x : centre.y, low, high);
            const float base = frameEdge + direction * length;
            if (upright) {
                return Array<Vec2, 3>{Vec2{across - half, base}, Vec2{across + half, base}, Vec2{across, frameEdge}};
            }
            return Array<Vec2, 3>{Vec2{base, across - half}, Vec2{base, across + half}, Vec2{frameEdge, across}};
        }

        void AddDim(TutorialOverlayLayout& layout, float x, float y, float right, float bottom) {
            if (right > x && bottom > y) {
                layout.dim.push_back(Rect{x, y, right - x, bottom - y});
            }
        }

        /// The output around @p hole: across the whole width above and below it, then left and right of it
        void DimAround(TutorialOverlayLayout& layout, const Rect& output, const Rect& hole) {
            AddDim(layout, output.x, output.y, RightOf(output), hole.y);
            AddDim(layout, output.x, BottomOf(hole), RightOf(output), BottomOf(output));
            AddDim(layout, output.x, hole.y, hole.x, BottomOf(hole));
            AddDim(layout, RightOf(hole), hole.y, RightOf(output), BottomOf(hole));
        }

    }  // namespace

    TutorialOverlayLayout LayOutTutorialOverlay(const TutorialOverlayLayoutInput& input) {
        TutorialOverlayLayout layout;
        const Rect& safe = input.safe;
        const Vec2 size{std::clamp(input.plateSize.x, 0.0f, std::max(safe.w, 0.0f)), std::clamp(input.plateSize.y, 0.0f, std::max(safe.h, 0.0f))};

        const Optional<Rect> target = input.target.has_value() ? Clip(*input.target, input.output) : Optional<Rect>{};
        const Optional<Rect> keepClear = input.keepClear.has_value() ? Clip(*input.keepClear, input.output) : Optional<Rect>{};
        if (!target.has_value()) {
            if (input.dim && !input.targetWritten) {
                layout.dim.push_back(input.output);
            }
            layout.plate = PlaceAtEdge(TutorialPlateSide::Below, size, safe);
            for (const TutorialPlateSide edge : EnumUtils<TutorialPlateSide>::Values()) {
                const Rect plate = PlaceAtEdge(edge, size, safe);
                if (!Covers(plate, keepClear)) {
                    layout.plate = plate;
                    break;
                }
            }
            return layout;
        }

        const float padding = std::max(input.framePadding, 0.0f);
        const Rect padded{target->x - padding, target->y - padding, target->w + 2.0f * padding, target->h + 2.0f * padding};
        const Rect frame = Clip(padded, input.output).value_or(*target);
        layout.frame = frame;
        if (input.dim) {
            DimAround(layout, input.output, frame);
        }
        const auto placeOn = [&](TutorialPlateSide side, const Optional<Rect>& keep) {
            const Optional<Rect> beside = PlaceBeside(side, frame, size, safe, input.gap);
            if (!beside.has_value()) {
                return false;
            }
            Rect plate = *beside;
            if (Covers(plate, keep)) {
                const Optional<Rect> past = PlaceBeside(side, *keep, size, safe, input.gap);
                if (!past.has_value()) {
                    return false;
                }
                // Only the axis of the side: across it the plate stays with the frame
                if (side == TutorialPlateSide::Below || side == TutorialPlateSide::Above) {
                    plate.y = past->y;
                } else {
                    plate.x = past->x;
                }
            }
            const float moved = std::abs(plate.x - beside->x) + std::abs(plate.y - beside->y);
            layout.plate = plate;
            layout.arrow = MakeArrow(side, frame, plate, input.arrowSize, input.arrowSize + moved);
            return true;
        };
        const auto placeOnASide = [&](const Optional<Rect>& keep) {
            if (placeOn(input.plateSide, keep)) {
                return true;
            }
            for (const TutorialPlateSide side : EnumUtils<TutorialPlateSide>::Values()) {
                if (side != input.plateSide && placeOn(side, keep)) {
                    return true;
                }
            }
            return false;
        };
        // The target comes first: a rect that no side is clear of is given up before the place beside it
        if (!placeOnASide(keepClear) && !placeOnASide({})) {
            layout.plate = PlaceAtEdge(FindFarthestEdge(CentreOf(*target), safe), size, safe);
        }
        return layout;
    }

}  // namespace BECore
