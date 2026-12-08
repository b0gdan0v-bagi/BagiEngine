#pragma once

#include <BECore/Reflection/FieldAttributes.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <algorithm>
#include <cmath>
#include <limits>

namespace BECore::FieldPresentation {

    /// Integer values are rounded to a whole number after an edit, floating ones are kept
    CORE_ENUM(NumberKind, uint8_t, Integer, Float)

    /// Slider = a field with a `range`, Drag = every other number
    CORE_ENUM(NumberWidget, uint8_t, Drag, Slider)

    /// Which axis a number is, by its name: the inspector tints the field of one
    CORE_ENUM(Axis, uint8_t, None, X, Y, Z)

    /// The speed of a drag with no `step`, per kind (ImGui units per pixel of mouse travel)
    inline constexpr double kIntegerDragSpeed = 1.0;
    inline constexpr double kFloatDragSpeed = 0.1;

    /// The share of its range a ranged number moves by per pixel of a drag
    inline constexpr double kRangeDragShare = 1.0 / 200.0;

    /// How the inspector draws and constrains one numeric field: the decisions of `DrawNumber`, as plain data
    struct Presentation {
        NumberKind kind = NumberKind::Float;
        NumberWidget widget = NumberWidget::Drag;
        double rangeMin = 0.0;  ///< Slider: the lowest value
        double rangeMax = 0.0;  ///< Slider: the highest value
        double speed = kFloatDragSpeed;
        double snapStep = 0.0;  ///< 0: an edit is not snapped
        StringView tooltip{};   ///< empty: none
        bool disabled = false;  ///< `readonly`
    };

    /**
     * @brief The presentation of a numeric field with @p attributes
     *
     * A range with `rangeMin >= rangeMax` and a step `<= 0` count as absent: the field is a drag and an edit is not
     * snapped. `speed` is `kRangeDragShare` of the range of a slider; of a drag, the step when there is one and the default
     * of the kind otherwise.
     */
    Presentation Describe(const FieldAttributes& attributes, NumberKind kind);

    /// The grid point of `min + k * step` nearest to @p value (halves go up). A step `<= 0` leaves @p value as it is
    double SnapToStep(double value, double min, double step);

    /**
     * @brief The value an edit leaves in the field: clamped to the range and snapped to the step from the range's start
     *        (from 0 with no range), then rounded for an integer kind
     *
     * The result stays inside the range even when its `max` is not on the grid. A field with no range is not clamped.
     */
    double Constrain(const Presentation& presentation, double value);

    /**
     * @brief The value a drag of @p pixels leaves in a field that held @p atPress when the drag began
     *
     * Counted from the press, never from the frame before, so nothing drifts and a speed below one still moves an integer.
     */
    double Dragged(const Presentation& presentation, double atPress, double pixels);

    /// The axis of a number named exactly `x`, `y` or `z`
    Axis AxisOf(StringView name);

    /// @p value as a @p T: rounded for an integer type and clamped to the limits of @p T (a double above them does not overflow)
    template <typename T>
    T FromDouble(double value) {
        if constexpr (std::is_floating_point_v<T>) {
            return static_cast<T>(value);
        } else {
            constexpr double kLowest = static_cast<double>(std::numeric_limits<T>::lowest());
            constexpr double kHighest = static_cast<double>(std::numeric_limits<T>::max());
            const double rounded = std::round(value);
            if (rounded <= kLowest) {
                return std::numeric_limits<T>::lowest();
            }
            if (rounded >= kHighest) {
                return std::numeric_limits<T>::max();
            }
            return static_cast<T>(rounded);
        }
    }

    /// An integer with more digits than a `double` holds (a hash, an id)
    template <typename T>
    concept WideInteger = std::is_integral_v<T> && (std::numeric_limits<T>::digits > std::numeric_limits<double>::digits);

    namespace Detail {

        /// @p value up by @p amount, stopping at the highest @p T
        template <WideInteger T>
        T AddSaturated(T value, uint64_t amount) {
            // Unsigned: the room above a negative number does not fit a signed one
            const uint64_t room = static_cast<uint64_t>(std::numeric_limits<T>::max()) - static_cast<uint64_t>(value);
            return amount < room ? static_cast<T>(static_cast<uint64_t>(value) + amount) : std::numeric_limits<T>::max();
        }

        /// @p value down by @p amount, stopping at the lowest @p T
        template <WideInteger T>
        T SubtractSaturated(T value, uint64_t amount) {
            const uint64_t room = static_cast<uint64_t>(value) - static_cast<uint64_t>(std::numeric_limits<T>::lowest());
            return amount < room ? static_cast<T>(static_cast<uint64_t>(value) - amount) : std::numeric_limits<T>::lowest();
        }

        /// The point of `start + k * step` nearest to @p value (halves go up), stopping at the limits of @p T. @p step is above zero
        template <WideInteger T>
        T SnapWholeToStep(T value, T start, uint64_t step) {
            const bool above = value >= start;
            const uint64_t distance = above ? static_cast<uint64_t>(value) - static_cast<uint64_t>(start) : static_cast<uint64_t>(start) - static_cast<uint64_t>(value);
            const uint64_t rest = distance % step;
            // How far the grid point at or below the value is
            const uint64_t down = above || rest == 0 ? rest : step - rest;
            if (down == 0) {
                return value;
            }
            const uint64_t up = step - down;
            return down < up ? SubtractSaturated(value, down) : AddSaturated(value, up);
        }

    }  // namespace Detail

    /**
     * @brief `Constrain` for a value of type @p T
     *
     * A `WideInteger` never goes through `double`: it is snapped and clamped in whole numbers, the step and the start of its grid rounded to whole ones
     * (a step below one is one). With neither a range nor a step it stays as it is.
     */
    template <typename T>
    T ConstrainValue(const Presentation& presentation, T value) {
        if constexpr (WideInteger<T>) {
            const bool hasRange = presentation.widget == NumberWidget::Slider;
            if (presentation.snapStep > 0.0) {
                const T start = hasRange ? FromDouble<T>(presentation.rangeMin) : T{0};
                value = Detail::SnapWholeToStep(value, start, std::max<uint64_t>(FromDouble<uint64_t>(presentation.snapStep), 1));
            }
            if (hasRange) {
                const T low = FromDouble<T>(std::ceil(presentation.rangeMin));
                const T high = FromDouble<T>(std::floor(presentation.rangeMax));
                value = low <= high ? std::clamp(value, low, high) : FromDouble<T>(presentation.rangeMin);
            }
            return value;
        } else {
            return FromDouble<T>(Constrain(presentation, static_cast<double>(value)));
        }
    }

    /// `Dragged` for a value of type @p T: a `WideInteger` moves from the exact value at the press by the whole number nearest to the drag
    template <typename T>
    T DraggedValue(const Presentation& presentation, T atPress, double pixels) {
        if constexpr (WideInteger<T>) {
            const double travel = pixels * presentation.speed;
            const uint64_t amount = FromDouble<uint64_t>(std::abs(travel));
            return ConstrainValue(presentation, travel < 0.0 ? Detail::SubtractSaturated(atPress, amount) : Detail::AddSaturated(atPress, amount));
        } else {
            return FromDouble<T>(Dragged(presentation, static_cast<double>(atPress), pixels));
        }
    }

}  // namespace BECore::FieldPresentation
