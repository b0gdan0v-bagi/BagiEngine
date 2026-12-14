#include "CubeField.h"

#include <Stress/StressRandom.h>
#include <numbers>

namespace BECore::Stress {

    namespace {

        // Of the cell: below 1 / sqrt(2), so that the diagonal of a turning cube stays inside it
        constexpr float kMinCellShare = 0.4f;
        constexpr float kMaxCellShare = 0.65f;
        constexpr float kMinChannel = 90.0f;
        constexpr float kMaxChannel = 255.0f;
        constexpr float kFullTurnRadians = 2.0f * std::numbers::pi_v<float>;

        constexpr uint64_t kSaltSide = 1;
        constexpr uint64_t kSaltRed = 2;
        constexpr uint64_t kSaltGreen = 3;
        constexpr uint64_t kSaltBlue = 4;
        constexpr uint64_t kSaltPhase = 5;
        constexpr uint64_t kSaltRate = 6;
        constexpr uint64_t kSaltDirection = 7;

        uint8_t Channel(uint32_t index, uint64_t salt) {
            return static_cast<uint8_t>(Between(kMinChannel, kMaxChannel, Unit(index, salt)));
        }

    }  // namespace

    CubePlacement PlaceCube(uint32_t index, uint32_t count, uint32_t world) {
        const uint32_t columns = std::max(1u, static_cast<uint32_t>(std::ceil(std::sqrt(static_cast<double>(count)))));
        const float fieldSide = kCubeFieldSide * static_cast<float>(world);
        const float cell = fieldSide / static_cast<float>(columns);

        CubePlacement placement;
        placement.side = std::min(kCubeMaxSide, cell * Between(kMinCellShare, kMaxCellShare, Unit(index, kSaltSide)));
        // A side above the floor: the bottom face is half a side clear of it, so the shadow shows apart from the cube
        placement.position = Vec3{(static_cast<float>(index % columns) + 0.5f) * cell - 0.5f * fieldSide, placement.side, (static_cast<float>(index / columns) + 0.5f) * cell - 0.5f * fieldSide};
        placement.tint = Color{Channel(index, kSaltRed), Channel(index, kSaltGreen), Channel(index, kSaltBlue), 255};
        placement.phase = Unit(index, kSaltPhase) * kFullTurnRadians;
        const float rate = Between(kCubeMinRate, kCubeMaxRate, Unit(index, kSaltRate));
        placement.rate = Hash(index, kSaltDirection) % 2 == 0 ? rate : -rate;
        return placement;
    }

}  // namespace BECore::Stress
