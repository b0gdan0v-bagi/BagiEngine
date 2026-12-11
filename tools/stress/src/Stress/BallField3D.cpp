#include "BallField3D.h"

#include <EASTL/algorithm.h>
#include <Stress/BallField.h>
#include <cmath>
#include <numbers>

namespace BECore::Stress {

    namespace {

        constexpr float kPi = std::numbers::pi_v<float>;
        /// Each time the objects do not fit, they shrink by this much; the loop ends at the first radius that fits
        constexpr float kShrink = 0.98f;
        constexpr StressPhysicsShape kMixedTable[] = {StressPhysicsShape::Sphere, StressPhysicsShape::Box, StressPhysicsShape::Capsule, StressPhysicsShape::Hull};

        /// How many places fit along a side of the box for objects of @p radius: one less than fits, so that a layer that stands half a place to the side stays inside
        uint32_t PlacesAlongSide(float radius) {
            return static_cast<uint32_t>(eastl::max(2.0f * kBoxHalfExtent3D / (kObjectPitch3D * radius) - 1.0f, 1.0f));
        }

        uint32_t LayersFor(uint32_t count, uint32_t places) {
            const uint64_t perLayer = static_cast<uint64_t>(places) * places;
            return static_cast<uint32_t>((count + perLayer - 1) / perLayer);
        }

        /// The settled mode needs more height a layer than the lattice, so it decides
        bool Fits(uint32_t count, float radius) {
            const float top = static_cast<float>(LayersFor(count, PlacesAlongSide(radius))) * kShelfPitch3D * radius;
            return top <= kFillHeight3D;
        }

    }  // namespace

    BallField3D::BallField3D(uint32_t count) {
        const float objects = static_cast<float>(eastl::max(count, 1u));
        // The radius at which the layers of the whole box floor's area, each kShelfPitch3D radii tall, come to kFillHeight3D
        const float area = 4.0f * kBoxHalfExtent3D * kBoxHalfExtent3D;
        _radius = eastl::min(kMaxObjectRadius3D, std::cbrt(area * kFillHeight3D / (objects * kObjectPitch3D * kObjectPitch3D * kShelfPitch3D)));
        while (!Fits(count, _radius)) {
            _radius *= kShrink;
        }
        _places = PlacesAlongSide(_radius);
    }

    Vec3 BallField3D::PlaceOf(uint32_t index, StressPhysicsMode mode) const {
        const float pitch = kObjectPitch3D * _radius;
        const uint32_t perLayer = GetPlacesPerLayer();
        const uint32_t layer = index / perLayer;
        const uint32_t inLayer = index % perLayer;
        const float column = static_cast<float>(inLayer % _places + 1);
        const float row = static_cast<float>(inLayer / _places + 1);
        const float left = -kBoxHalfExtent3D;
        if (mode == StressPhysicsMode::Settled) {
            return {left + column * pitch, static_cast<float>(layer) * kShelfPitch3D * _radius + _radius, left + row * pitch};
        }
        const float shift = layer % 2 == 0 ? 0.0f : 0.5f * pitch;
        return {left + column * pitch + shift, _radius + static_cast<float>(layer) * pitch, left + row * pitch};
    }

    uint32_t BallField3D::GetShelfCount(uint32_t objects) const {
        const uint32_t layers = LayersFor(objects, _places);
        return layers > 0 ? layers - 1 : 0;
    }

    float BallField3D::GetShelfTop(uint32_t level) const {
        return static_cast<float>(level) * kShelfPitch3D * _radius;
    }

    StressPhysicsShape ShapeOf(uint32_t index, StressPhysicsShape shape) {
        return shape == StressPhysicsShape::Mixed ? kMixedTable[index % std::size(kMixedTable)] : shape;
    }

    Vec3 ShakeOffset3D(uint64_t step, float radius) {
        const float turn = 2.0f * kPi * static_cast<float>(step % kShakePeriodSteps) / static_cast<float>(kShakePeriodSteps);
        // Twice up and down and three times to the front and back for each way to the side: the three never peak together
        return {kShakeRadiiX3D * radius * std::sin(turn), kShakeRadiiY3D * radius * std::sin(2.0f * turn), kShakeRadiiZ3D * radius * std::sin(3.0f * turn)};
    }

}  // namespace BECore::Stress
