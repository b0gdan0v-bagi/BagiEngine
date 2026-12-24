#include "UIChartView.h"

#include <cmath>

namespace BECore {

    namespace {

        /// A span this share short of the automatic one has reached it: the factors of a zoom in and out back do not multiply to exactly 1
        constexpr double kReturnSlack = 1.0e-6;

    }  // namespace

    void UIChartView::Zoom(UIChartAxis axis, const UIChartMath::Range& automatic, double share, double factor) {
        if (!(factor > 0.0) || !std::isfinite(factor) || factor == 1.0) {
            return;
        }
        const UIChartMath::Range shown = Show(axis, automatic);
        const double span = shown.max - shown.min;
        const double full = automatic.max - automatic.min;
        if (factor > 1.0 && span * factor >= full * (1.0 - kReturnSlack)) {
            Follow(axis);
            return;
        }
        if (factor < 1.0 && span * factor < full * kMinSpanShare) {
            return;
        }
        const double pivot = shown.min + span * (std::isfinite(share) ? std::clamp(share, 0.0, 1.0) : 0.5);
        Hold(axis, {pivot - (pivot - shown.min) * factor, pivot + (shown.max - pivot) * factor}, automatic);
    }

    void UIChartView::Pan(UIChartAxis axis, const UIChartMath::Range& automatic, double share) {
        if (!std::isfinite(share) || share == 0.0) {
            return;
        }
        const UIChartMath::Range shown = Show(axis, automatic);
        const double shift = (shown.max - shown.min) * std::clamp(share, -kMaxPanShare, kMaxPanShare);
        Hold(axis, {shown.min + shift, shown.max + shift}, automatic);
    }

    void UIChartView::Follow(UIChartAxis axis) {
        if (At(axis)) {
            At(axis).reset();
            ++_revision;
        }
    }

    void UIChartView::Hold(UIChartAxis axis, UIChartMath::Range next, const UIChartMath::Range& automatic) {
        const double centre = 0.5 * next.min + 0.5 * next.max;
        const double back = std::clamp(centre, automatic.min, automatic.max) - centre;
        next = {next.min + back, next.max + back};
        if (!UIChartMath::IsUsable(next)) {
            return;
        }
        const UIChartMath::Range shown = Show(axis, automatic);
        if (next.min == shown.min && next.max == shown.max) {
            return;
        }
        At(axis) = next;
        ++_revision;
    }

}  // namespace BECore
