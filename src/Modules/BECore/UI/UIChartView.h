#pragma once

#include <BECore/Types/Types.h>
#include <BECore/UI/UIChartMath.h>
#include <BECore/Utils/EnumUtils.h>
#include <cstdint>

namespace BECore {

    CORE_ENUM(UIChartAxis, uint8_t, X, Y)

    /**
     * @brief What a person zoomed and dragged a chart to: each axis on its own, either following the data or holding a range of its own.
     *
     * Pure, and keeps no data: each call takes the automatic range of the axis at that moment, so a held range stays while the data grow. A held range is never narrower than
     * `UIChartMath::IsUsable` nor than kMinSpanShare of the automatic one, a zoom out that reaches the automatic span lets the axis follow the data again, and a change keeps the
     * centre of the range inside the automatic one. A factor or a shift that is not a number changes nothing.
     */
    class UIChartView {
    public:
        /// Of the automatic span: past this zoom the points far off the plot are not placed exactly enough in a float, and a line to them would lean
        static constexpr double kMinSpanShare = 1.0e-4;
        /// The most a single pan moves, in spans of the shown range
        static constexpr double kMaxPanShare = 100.0;

        /// The range the axis shows: its own, or @p automatic
        [[nodiscard]] UIChartMath::Range Show(UIChartAxis axis, const UIChartMath::Range& automatic) const {
            return At(axis).value_or(automatic);
        }

        /// Some axis holds a range of its own
        [[nodiscard]] bool IsMoved() const {
            return _x.has_value() || _y.has_value();
        }

        /// Moves with every change of a held range
        [[nodiscard]] uint32_t GetRevision() const {
            return _revision;
        }

        /// The shown span becomes @p factor times what it is, the value at @p share of it (0 its lower end, 1 its upper one) staying where it is
        void Zoom(UIChartAxis axis, const UIChartMath::Range& automatic, double share, double factor);

        /// Moves the shown range up by @p share of its span
        void Pan(UIChartAxis axis, const UIChartMath::Range& automatic, double share);

        /// The axis follows the data again
        void Follow(UIChartAxis axis);

        void Reset() {
            Follow(UIChartAxis::X);
            Follow(UIChartAxis::Y);
        }

    private:
        [[nodiscard]] const Optional<UIChartMath::Range>& At(UIChartAxis axis) const {
            return axis == UIChartAxis::X ? _x : _y;
        }
        [[nodiscard]] Optional<UIChartMath::Range>& At(UIChartAxis axis) {
            return axis == UIChartAxis::X ? _x : _y;
        }

        /// Takes @p next, its centre brought inside @p automatic, as the range of the axis
        void Hold(UIChartAxis axis, UIChartMath::Range next, const UIChartMath::Range& automatic);

        Optional<UIChartMath::Range> _x;
        Optional<UIChartMath::Range> _y;
        uint32_t _revision = 0;
    };

}  // namespace BECore
