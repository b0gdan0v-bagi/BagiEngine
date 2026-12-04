#pragma once

#include <cmath>
#include <cstdint>
#include <numbers>

namespace BECore {

    struct SinCos {
        float sine = 0.0f;
        float cosine = 1.0f;
    };

    /**
     * @brief The sine and the cosine of @p radians, inline: for code that turns many things a frame, where the call into the C library is the cost
     *
     * Computed in double, so each is the float nearest to the true value but for a rare tie. The same bits on every platform within the range it
     * reduces itself; far outside it, and for an infinity or a NaN, the C library answers.
     */
    [[nodiscard]] inline SinCos MakeSinCos(float radians) {
        constexpr float kReducedRange = 1.0e5f;  // the quarter turns times pi/2 stay exact enough in double for a float result
        if (!(std::abs(radians) < kReducedRange)) {
            return {std::sin(radians), std::cos(radians)};
        }
        constexpr double kQuarterTurn = std::numbers::pi / 2.0;
        const double angle = radians;
        const double quarters = std::floor(angle * (1.0 / kQuarterTurn) + 0.5);
        const double x = angle - quarters * kQuarterTurn;  // in [-pi/4, pi/4], where the series below end under the precision of a float
        const double xx = x * x;
        const double sine = x * (1.0 + xx * (-1.0 / 6.0 + xx * (1.0 / 120.0 + xx * (-1.0 / 5040.0 + xx * (1.0 / 362880.0 - xx * (1.0 / 39916800.0))))));
        const double cosine = 1.0 + xx * (-1.0 / 2.0 + xx * (1.0 / 24.0 + xx * (-1.0 / 720.0 + xx * (1.0 / 40320.0 + xx * (-1.0 / 3628800.0 + xx * (1.0 / 479001600.0))))));
        // Selects and no jumps: the quarter of a spinning thing is nothing a branch predictor can learn
        const auto quarter = static_cast<int32_t>(quarters);
        const bool swapped = (quarter & 1) != 0;
        const double s = swapped ? cosine : sine;
        const double c = swapped ? sine : cosine;
        return {static_cast<float>((quarter & 2) != 0 ? -s : s), static_cast<float>(((quarter + 1) & 2) != 0 ? -c : c)};
    }

}  // namespace BECore
