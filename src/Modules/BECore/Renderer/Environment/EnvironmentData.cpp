#include "EnvironmentData.h"

#include <cmath>

namespace BECore {

    std::expected<void, String> EnvironmentData::Validate() const {
        if (height == 0 || width != height * 2 || width > kEnvironmentMaxWidth) {
            return std::unexpected(Format("the environment is {} x {}: the width must be twice the height and at most {}", width, height, kEnvironmentMaxWidth));
        }
        if (levelCount == 0 || levelCount > kEnvironmentMaxLevels) {
            return std::unexpected(Format("the environment has {} levels: 1 to {} are allowed", levelCount, kEnvironmentMaxLevels));
        }
        if (const auto image = ValidateHdrImage(AsHdrImage()); !image) {
            return image;
        }
        for (const Vec3& coefficient : irradiance) {
            if (!std::isfinite(coefficient.x) || !std::isfinite(coefficient.y) || !std::isfinite(coefficient.z)) {
                return std::unexpected(String("the environment's irradiance has a coefficient that is not finite"));
            }
        }
        return {};
    }

}  // namespace BECore
