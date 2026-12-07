#include "StressCubeComponent.h"

#include <BECore/GameManager/CoreManager.h>
#include <BECore/Time/Time.h>
#include <Generated/StressCubeComponent.gen.hpp>
#include <Stress/StressGame.h>
#include <Stress/StressNames.h>
#include <numbers>

namespace BECore::Stress {

    namespace {

        constexpr float kCubeSide = 1.8f;
        constexpr Vec3 kCameraPosition{0.0f, 4.0f, 4.5f};
        constexpr Vec3 kCameraTarget{0.0f, -1.0f, 0.0f};
        constexpr float kFloorTop = -1.7f;  // below every corner of the cube, however it is turned
        constexpr float kFloorSide = 8.0f;
        constexpr float kFloorThickness = 0.2f;
        constexpr Color kFloorTint{150, 175, 205, 255};
        constexpr Vec3 kLightDirection{0.7f, -1.0f, -0.2f};  // the shadow falls to the right of the cube, where the camera sees it
        constexpr Vec3 kShadowCenter{0.6f, -1.0f, -0.2f};    // between the cube and its shadow
        constexpr float kShadowRadius = 3.5f;
        constexpr uint32_t kShadowResolution = 1024;
        constexpr float kShadowBias = 0.03f;
        constexpr float kTiltRadians = 0.5f;  // towards the camera, so that the top shows too
        constexpr double kTurnRadiansPerSecond = 0.8;
        constexpr double kFullTurnRadians = 2.0 * std::numbers::pi;

        /// The cube @p seconds of game time after the start
        Mat4 CubeModel(double seconds) {
            // Cut to one turn in double: a float of the whole angle would move in steps after hours of play
            const float angle = static_cast<float>(std::fmod(seconds * kTurnRadiansPerSecond, kFullTurnRadians));
            return Mat4::RotationX(kTiltRadians) * Mat4::RotationY(angle) * Mat4::Scale(Vec3{kCubeSide, kCubeSide, kCubeSide});
        }

    }  // namespace

    void StressCubeComponent::OnAttached() {
        _stage.ReleaseAtCleanUp();
    }

    void StressCubeComponent::OnDraw() {
        if (StressGame::GetActive() == nullptr) {
            return;
        }
        IRenderer* const renderer = _stage.Prepare();
        if (renderer == nullptr) {
            return;
        }
        Scene3D& scene = _stage.GetScene();
        if (scene.instances.empty()) {
            Build();
        }

        scene.instances.front().model = CubeModel(CoreManager::GetTime().GetTotalTime());
        _stage.Render(*renderer, StressNames::cube);
    }

    void StressCubeComponent::Build() {
        Scene3D& scene = _stage.GetScene();
        scene.camera.position = kCameraPosition;
        scene.camera.target = kCameraTarget;
        scene.light.direction = kLightDirection;
        scene.light.shadow = DirectionalShadow{.center = kShadowCenter, .radius = kShadowRadius, .resolution = kShadowResolution, .bias = kShadowBias};
        scene.instances.push_back(MeshInstance{.mesh = _stage.GetMesh(), .material = Material{.texture = _stage.GetChecker()}});  // the cube: OnDraw() turns the first one
        const Mat4 floor = Mat4::Translation(Vec3{0.0f, kFloorTop - 0.5f * kFloorThickness, 0.0f}) * Mat4::Scale(Vec3{kFloorSide, kFloorThickness, kFloorSide});
        scene.instances.push_back(MeshInstance{.mesh = _stage.GetMesh(), .material = Material{.tint = kFloorTint}, .model = floor});
    }

}  // namespace BECore::Stress
