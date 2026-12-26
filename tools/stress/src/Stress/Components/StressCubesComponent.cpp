#include "StressCubesComponent.h"

#include <BECore/GameManager/CoreManager.h>
#include <BECore/Time/Time.h>
#include <Events/SceneEvents.h>
#include <Generated/StressCubesComponent.gen.hpp>
#include <Stress/CubeField.h>
#include <Stress/StressContext.h>
#include <Stress/StressNames.h>
#include <Stress/StressPost.h>
#include <cmath>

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
        constexpr float kReflectingFloorRoughness = 0.1f;  // under `--stress-post=ssr`: smooth enough to reflect, a little rough so that the blur is read
        constexpr uint32_t kCubeMotionOwner = 1;           // of MakeMotionId(); the part is the cube's index

        // The decals keep their size whatever their count: a few lie within the field, many reach far past what the camera sees
        constexpr float kDecalPitch = kCubeFieldSide / 8.0f;
        constexpr float kDecalSide = 0.8f * kDecalPitch;
        constexpr float kDecalHeight = 0.4f;  // about the floor's top, so the sides of the cubes turn away from it
        constexpr Color kTexturedDecalTint{255, 170, 60, 220};
        constexpr Color kPlainDecalTint{60, 120, 230, 160};

        /// Lays @p count decals row by row in a square grid about the origin, textured and plain ones in turn: two bindings, so two draws
        void LayDecals(uint32_t count, const IntrusivePtr<ITexture>& checker, Vector<Decal>& decals) {
            decals.clear();
            decals.reserve(count);
            const auto columns = static_cast<uint32_t>(std::ceil(std::sqrt(static_cast<double>(count))));
            const float first = -0.5f * kDecalPitch * static_cast<float>(columns - 1);
            const Mat4 size = Mat4::Scale(Vec3{kDecalSide, kDecalHeight, kDecalSide});
            for (uint32_t i = 0; i < count; ++i) {
                const Vec3 place{first + kDecalPitch * static_cast<float>(i % columns), 0.0f, first + kDecalPitch * static_cast<float>(i / columns)};
                const bool textured = (i % columns + i / columns) % 2 == 0;
                decals.push_back(Decal{.model = Mat4::Translation(place) * size, .material = textured ? Material{.texture = checker, .tint = kTexturedDecalTint} : Material{.tint = kPlainDecalTint}});
            }
        }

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
        const QualityLevel level = CoreManager::GetRenderQuality().GetShownLevel();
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

        LayDecals(settings.load.decals, _stage.GetChecker(), scene.decals);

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
        const float floorRoughness = settings.post.screenReflections ? kReflectingFloorRoughness : 1.0f;
        scene.instances.push_back(MeshInstance{.mesh = _stage.GetMesh(), .material = Material{.tint = kFloorTint, .roughness = floorRoughness}, .model = floor});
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
