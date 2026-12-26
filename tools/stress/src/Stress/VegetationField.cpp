#include "VegetationField.h"

#include <Stress/StressRandom.h>

namespace BECore::Stress {

    namespace {

        constexpr float kDegreesPerTurn = 360.0f;

        constexpr uint64_t kSaltKind = 1;
        constexpr uint64_t kSaltX = 2;
        constexpr uint64_t kSaltZ = 3;
        constexpr uint64_t kSaltTurn = 4;
        constexpr uint64_t kSaltScale = 5;

        struct ScaleRange {
            float low = 1.0f;
            float high = 1.0f;
        };

        constexpr ScaleRange kGrassScale{0.7f, 1.3f};
        constexpr ScaleRange kFlowerScale{0.8f, 1.2f};
        constexpr ScaleRange kTreeScale{0.75f, 1.15f};

        VegetationKind KindOf(float unit) {
            if (unit < kVegetationTreeShare) {
                return VegetationKind::Tree;
            }
            return unit < kVegetationTreeShare + kVegetationFlowerShare ? VegetationKind::Flower : VegetationKind::Grass;
        }

        ScaleRange ScaleOf(VegetationKind kind) {
            if (kind == VegetationKind::Tree) {
                return kTreeScale;
            }
            return kind == VegetationKind::Flower ? kFlowerScale : kGrassScale;
        }

        /// From -half to +half of the field's side
        float Across(uint32_t index, uint64_t salt) {
            return Between(-0.5f * kVegetationFieldSide, 0.5f * kVegetationFieldSide, Unit(index, salt));
        }

    }  // namespace

    VegetationPlacement PlaceVegetation(uint32_t index) {
        VegetationPlacement placement;
        placement.kind = KindOf(Unit(index, kSaltKind));
        placement.position = Vec3{Across(index, kSaltX), 0.0f, Across(index, kSaltZ)};
        placement.turn = Unit(index, kSaltTurn) * kDegreesPerTurn;
        const ScaleRange scale = ScaleOf(placement.kind);
        placement.scale = Between(scale.low, scale.high, Unit(index, kSaltScale));
        return placement;
    }

}  // namespace BECore::Stress
