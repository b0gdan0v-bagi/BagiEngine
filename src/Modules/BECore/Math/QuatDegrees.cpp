#include "QuatDegrees.h"

#include <BECore/Math/SinCos.h>
#include <cmath>
#include <numbers>

namespace BECore {

    namespace {

        constexpr float kHalfRadiansPerDegree = std::numbers::pi_v<float> / 360.0f;

    }  // namespace

    Quat QuatFromAxisDegrees(const Vec3& axis, float degrees) {
        // In double: the square of a large component is no float
        const double x = axis.x;
        const double y = axis.y;
        const double z = axis.z;
        const double length = std::sqrt(x * x + y * y + z * z);
        if (length == 0.0) {
            return {};
        }
        const SinCos half = MakeSinCos(degrees * kHalfRadiansPerDegree);
        const double scale = static_cast<double>(half.sine) / length;
        return {static_cast<float>(x * scale), static_cast<float>(y * scale), static_cast<float>(z * scale), half.cosine};
    }

    Quat QuatFromZDegrees(float degrees) {
        const SinCos half = MakeSinCos(degrees * kHalfRadiansPerDegree);
        return {0.0f, 0.0f, half.sine, half.cosine};
    }

    Optional<float> FiniteDegrees(double degrees) {
        // Written so that a NaN is refused too
        if (!(std::abs(degrees) <= static_cast<double>(std::numeric_limits<float>::max()))) {
            return std::nullopt;
        }
        return static_cast<float>(degrees);
    }

    Optional<Quat> QuatFromFiniteZDegrees(double degrees) {
        const Optional<float> finite = FiniteDegrees(degrees);
        if (!finite) {
            return std::nullopt;
        }
        return QuatFromZDegrees(*finite);
    }

    Quat QuatFromEulerDegrees(const Vec3& degrees) {
        return QuatFromAxisDegrees({0.0f, 1.0f, 0.0f}, degrees.y) * QuatFromAxisDegrees({1.0f, 0.0f, 0.0f}, degrees.x) * QuatFromZDegrees(degrees.z);
    }

    Quat ComposeTurns(const Quat& a, const Quat& b) {
        return (a * b).Normalized();
    }

}  // namespace BECore
