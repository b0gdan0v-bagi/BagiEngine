#include "StressCubesComponent.h"

#include <BECore/GameManager/CoreManager.h>
#include <BECore/Time/Time.h>
#include <Events/SceneEvents.h>
#include <Generated/StressCubesComponent.gen.hpp>
#include <Stress/CubeField.h>
#include <Stress/StressContext.h>
#include <Stress/StressNames.h>
#include <Stress/StressPost.h>

namespace BECore::Stress {

    namespace {

        // The camera, the light and the shadow hold the whole field of a world of one view, whatever the count
        constexpr Vec3 kCameraPosition{0.0f, 9.5f, 10.5f};
        constexpr Vec3 kCameraTarget{0.0f, -0.5f, 0.0f};
        constexpr Vec3 kLightDirection{0.5f, -1.0f, -0.3f};
        constexpr Vec3 kShadowCenter{0.0f, 0.0f, 0.0f};
        constexpr float kShadowRadius = 9.0f;
        constexpr uint32_t kShadowResolution = 2048;
        constexpr float kShadowBias = 0.03f;
        constexpr float kFloorMargin = 2.0f;  // the floor past the field, both sides together
        constexpr float kFloorThickness = 0.2f;
        constexpr Color kFloorTint{150, 175, 205, 255};
        constexpr uint32_t kCubeMotionOwner = 1;  // of MakeMotionId(); the part is the cube's index

    }  // namespace

    void StressCubesComponent::OnAttached() {
        _stage.ReleaseAtCleanUp();
        SubscribeInScene<SceneEvents::SceneUpdateEvent, &StressCubesComponent::OnUpdate>(this);
    }

    void StressCubesComponent::OnUpdate(const SceneEvents::SceneUpdateEvent& /*event*/) {
        if (Refresh() != nullptr) {
            Turn(CoreManager::GetTime().GetTotalTime());
        }
    }

    void StressCubesComponent::OnDraw() {
        if (IRenderer* const renderer = Refresh()) {
            _stage.Render(*renderer, StressNames::cubes);
        }
    }

    IRenderer* StressCubesComponent::Refresh() {
        const StressContext* const context = FindStressContext(GetScene());
        if (context == nullptr) {
            return nullptr;
        }
        IRenderer* const renderer = _stage.Prepare();
        if (renderer == nullptr) {
            return nullptr;
        }
        // No instance: nothing was built yet, or the stage let go of what it had for another renderer
        const QualityLevel level = CoreManager::GetRenderQuality().GetLevel();
        if (_stage.GetScene().instances.empty() || context->GetState().Version() != _builtVersion || level != _builtLevel) {
            _builtVersion = context->GetState().Version();
            _builtLevel = level;
            Build(context->GetState().GetCount(), context->GetSettings());
        }
        return renderer;
    }

    void StressCubesComponent::Build(uint32_t count, const StressSettings& settings) {
        _stage.SetCullingEnabled(!settings.noCulling);
        _stage.ApplyPost(settings.post);
        Scene3D& scene = _stage.GetScene();
        scene.camera.position = kCameraPosition;
        scene.camera.target = kCameraTarget;
        scene.ambientOcclusion = MakeAmbientOcclusionSettings(settings.ambientOcclusion);
        scene.light.direction = kLightDirection;
        if (!settings.noShadow) {
            scene.light.shadow = DirectionalShadow{.center = kShadowCenter, .radius = kShadowRadius, .resolution = kShadowResolution, .bias = kShadowBias};
        }

        _cubes.clear();
        _cubes.reserve(count);
        scene.instances.clear();
        scene.instances.reserve(count + 1);
        for (uint32_t i = 0; i < count; ++i) {
            const CubePlacement cube = PlaceCube(i, count, settings.load.world);
            _cubes.push_back(cube);
            // Named, so that its turning is in the motion vectors; the floor does not move
            scene.instances.push_back(MeshInstance{.mesh = _stage.GetMesh(), .material = Material{.texture = _stage.GetChecker(), .tint = cube.tint}, .motionId = MakeMotionId(kCubeMotionOwner, i)});
        }
        const float floorSide = kCubeFieldSide * static_cast<float>(settings.load.world) + kFloorMargin;
        const Mat4 floor = Mat4::Translation(Vec3{0.0f, -0.5f * kFloorThickness, 0.0f}) * Mat4::Scale(Vec3{floorSide, kFloorThickness, floorSide});
        scene.instances.push_back(MeshInstance{.mesh = _stage.GetMesh(), .material = Material{.tint = kFloorTint}, .model = floor});
        Turn(CoreManager::GetTime().GetTotalTime());
        // The limits are written into the kept scene, so only a build that sets the shadow, the post, the occlusion and the scale anew undoes them
        scene.renderScale = 1.0f;
        ApplyRenderQuality(CoreManager::GetRenderQuality().GetLimits(), scene);
    }

    void StressCubesComponent::Turn(double seconds) {
        Vector<MeshInstance>& instances = _stage.GetScene().instances;
        for (size_t i = 0; i < _cubes.size(); ++i) {
            const CubePlacement& cube = _cubes[i];
            // Cut to one turn in double: a float of the whole angle would move in steps after hours of play
            const float angle = static_cast<float>(std::fmod(cube.phase + seconds * cube.rate, kFullTurnRadians));
            instances[i].model = Mat4::Translation(cube.position) * Mat4::RotationY(angle) * Mat4::Scale(Vec3{cube.side, cube.side, cube.side});
        }
    }

}  // namespace BECore::Stress
