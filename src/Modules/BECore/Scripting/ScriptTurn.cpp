#include "ScriptTurn.h"

#include <BECore/Math/QuatDegrees.h>
#include <cmath>

namespace BECore {

    std::expected<Optional<Quat>, LeafRefusal> ReadScriptTurn(const ScriptValue& value) {
        constexpr StringView kNotFinite = "a turn takes finite degrees";
        if (const Vec3* angles = std::get_if<Vec3>(&value)) {
            if (!std::isfinite(angles->x) || !std::isfinite(angles->y) || !std::isfinite(angles->z)) {
                return std::unexpected(LeafRefusal{PropertyErrorCode::out_of_range, String(kNotFinite)});
            }
            return QuatFromEulerDegrees(*angles);
        }
        const Optional<double> degrees = std::visit(
            [](const auto& held) -> Optional<double> {
                using T = std::remove_cvref_t<decltype(held)>;
                if constexpr (std::is_arithmetic_v<T> && !std::is_same_v<T, bool>) {
                    return static_cast<double>(held);
                } else {
                    return std::nullopt;
                }
            },
            value);
        if (!degrees) {
            return std::nullopt;
        }
        // Written so that a NaN is refused too
        if (!(std::abs(*degrees) <= static_cast<double>(std::numeric_limits<float>::max()))) {
            return std::unexpected(LeafRefusal{PropertyErrorCode::out_of_range, String(kNotFinite)});
        }
        return QuatFromZDegrees(static_cast<float>(*degrees));
    }

}  // namespace BECore
