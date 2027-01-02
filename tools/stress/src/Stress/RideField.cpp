#include "RideField.h"

#include <cmath>
#include <numbers>

namespace BECore::Stress {

    namespace {

        /// The side of the largest square that @p tiles fill
        uint32_t WholeSide(uint32_t tiles) {
            return static_cast<uint32_t>(std::sqrt(static_cast<double>(tiles)));
        }

        /// The middle of column (or row) @p line: even ones go to the + side, odd ones to the - side
        double MiddleOfLine(uint32_t line) {
            const double fromZero = (static_cast<double>(line / 2) + 0.5) * kRideTileSize;
            return line % 2 == 0 ? fromZero : -fromZero;
        }

    }  // namespace

    Vec3d PlaceRideTile(uint32_t index) {
        // The indices k * k to (k + 1) * (k + 1) - 1 are the cells that make a k x k square one wider and one deeper
        const uint32_t shell = WholeSide(index);
        const uint32_t rest = index - shell * shell;
        const uint32_t column = rest < shell ? shell : rest - shell;
        const uint32_t row = rest < shell ? rest : shell;
        return {MiddleOfLine(column), 0.0, MiddleOfLine(row)};
    }

    RidePose RideAt(uint32_t count, uint64_t frame) {
        const uint32_t side = WholeSide(count);
        // An odd side has one line more on the + side
        const double middle = side % 2 == 0 ? 0.0 : 0.5 * kRideTileSize;
        const double radius = 0.25 * kRideTileSize * static_cast<double>(side);
        const double angle = static_cast<double>(frame) * kRideMetresPerFrame / radius;
        RidePose pose;
        pose.place = {middle + radius * std::cos(angle), 0.0, middle + radius * std::sin(angle)};
        pose.yaw = static_cast<float>(std::remainder(std::numbers::pi - angle, 2.0 * std::numbers::pi));
        return pose;
    }

}  // namespace BECore::Stress
