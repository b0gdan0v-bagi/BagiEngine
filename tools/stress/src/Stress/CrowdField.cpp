#include "CrowdField.h"

#include <Stress/StressRandom.h>

namespace BECore::Stress {

    namespace {

        constexpr float kMaxStartSeconds = 4.0f;
        constexpr float kMinSpeed = 0.8f;
        constexpr float kMaxSpeed = 1.2f;

        constexpr uint64_t kSaltHeading = 1;
        constexpr uint64_t kSaltClip = 2;
        constexpr uint64_t kSaltStart = 3;
        constexpr uint64_t kSaltSpeed = 4;

    }  // namespace

    CrowdPlacement PlaceCharacter(uint32_t index, uint32_t count) {
        const uint32_t columns = std::max(1u, static_cast<uint32_t>(std::ceil(std::sqrt(static_cast<double>(count)))));
        const float cell = kCrowdFieldSide / static_cast<float>(columns);

        CrowdPlacement placement;
        placement.position = Vec3{(static_cast<float>(index % columns) + 0.5f) * cell - 0.5f * kCrowdFieldSide, 0.0f, (static_cast<float>(index / columns) + 0.5f) * cell - 0.5f * kCrowdFieldSide};
        placement.scale = std::min(kCrowdMaxScale, cell / (2.0f * kCrowdFigureReach));
        placement.heading = Between(-kCrowdMaxHeading, kCrowdMaxHeading, Unit(index, kSaltHeading));
        placement.walks = Hash(index, kSaltClip) % 2 == 0;
        placement.waves = index % kCrowdWaveEvery == 0;
        placement.startTime = Unit(index, kSaltStart) * kMaxStartSeconds;
        placement.speed = Between(kMinSpeed, kMaxSpeed, Unit(index, kSaltSpeed));
        return placement;
    }

}  // namespace BECore::Stress
