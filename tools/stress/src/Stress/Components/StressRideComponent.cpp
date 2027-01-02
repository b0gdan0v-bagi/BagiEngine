#include "StressRideComponent.h"

#include <BECore/Math/Quat.h>
#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Scene/Spatial/Camera3DComponent.h>
#include <BECore/Scene/Streaming/WorldStreamingComponent.h>
#include <BECore/Terrain/TerrainComponent.h>
#include <Events/SceneEvents.h>
#include <Generated/StressRideComponent.gen.hpp>
#include <Stress/RideField.h>
#include <Stress/StressContext.h>
#include <Stress/StressViewFlags.h>
#include <numbers>

namespace BECore::Stress {

    namespace {

        struct RideNames {
            // Written by tools/stress/assets/make_stress_terrain.py
            static constexpr auto tile = "nodes/StressRideTile"_intern;
        };

        /// From the middle of a square tile to its corners
        constexpr float kTileReach = static_cast<float>(0.5 * std::numbers::sqrt2 * kRideTileSize);
        constexpr float kMetresAboveGround = 14.0f;
        constexpr float kPitch = -0.1f;  // radians: a little down, so that the near chunks fill the picture
        constexpr Vec3 kUp{0.0f, 1.0f, 0.0f};
        constexpr Vec3 kRight{1.0f, 0.0f, 0.0f};

        Vector<WorldPiece> MakePieces(uint32_t count) {
            Vector<WorldPiece> pieces(count);
            for (uint32_t i = 0; i < count; ++i) {
                pieces[i].node = RideNames::tile;
                pieces[i].place = PlaceRideTile(i);
                pieces[i].radius = kTileReach;
            }
            return pieces;
        }

    }  // namespace

    void StressRideComponent::OnAttached() {
        SubscribeInScene<SceneEvents::SceneUpdateEvent, &StressRideComponent::OnUpdate>(this);
    }

    void StressRideComponent::OnUpdate(const SceneEvents::SceneUpdateEvent& /*event*/) {
        StressContext* const context = FindStressContext(GetScene());
        const auto world = GetNode().GetComponent<WorldStreamingComponent>();
        if (context == nullptr || !world) {
            return;
        }
        const StressState& state = context->GetState();
        if (state.Version() != _builtVersion) {
            if (_builtVersion == 0) {
                ApplyStressViewFlags(GetScene(), context->GetSettings(), StressViewNames::gradeLut);
            }
            _builtVersion = state.Version();
            _count = std::min(state.GetCount(), kMaxRideTiles);
            _frame = 0;
            world->SetPieces(MakePieces(_count));
        } else if (context->IsReadyToMeasure()) {
            ++_frame;
        } else if (world->IsSettled()) {
            context->SetReadyToMeasure(_builtVersion);
        }
        PlaceCamera();
    }

    void StressRideComponent::PlaceCamera() const {
        if (_count == 0) {
            return;
        }
        const RidePose pose = RideAt(_count, _frame);
        Vec3 position = GetScene().ToScene(pose.place);
        // Over the highest ground while the tile below is not there
        position.y = FindTerrainHeight(GetScene(), position.x, position.z).value_or(position.y + kRideMaxHeight) + kMetresAboveGround;
        for (const auto& node : GetScene().GetRootNode().GetChildren()) {
            if (TransformComponent* const transform = node->FindTransform(); transform != nullptr && node->GetComponent<Camera3DComponent>()) {
                transform->SetPosition(position);
                transform->SetRotation(Quat::FromAxisAngle(kUp, pose.yaw) * Quat::FromAxisAngle(kRight, kPitch));
            }
        }
    }

}  // namespace BECore::Stress
