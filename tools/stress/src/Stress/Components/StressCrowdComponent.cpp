#include "StressCrowdComponent.h"

#include <BECore/Scene/Scene.h>
#include <BECore/Scene/Spatial/AnimatorComponent.h>
#include <BECore/Scene/Spatial/Camera3DComponent.h>
#include <BECore/Scene/Spatial/DirectionalLightComponent.h>
#include <BECore/Scene/Spatial/ModelRendererComponent.h>
#include <BECore/Scene/Spatial/SceneSpatialSystem.h>
#include <Events/SceneEvents.h>
#include <Generated/StressCrowdComponent.gen.hpp>
#include <Stress/CrowdField.h>
#include <Stress/StressContext.h>
#include <Stress/StressPost.h>

namespace BECore::Stress {

    namespace {

        /// The clips and the joint of the figure, and what the scene calls its layer and its nodes
        struct CrowdNames {
            static constexpr auto character = "Character"_intern;
            static constexpr auto idle = "idle"_intern;
            static constexpr auto walk = "walk"_intern;
            static constexpr auto wave = "wave"_intern;
            static constexpr auto upperBody = "upper"_intern;
            static constexpr auto spine = "spine"_intern;
        };

        void Place(TransformComponent& transform, const CrowdPlacement& placement) {
            transform.SetPosition(placement.position);
            transform.SetScale(Vec3{placement.scale, placement.scale, placement.scale});
        }

    }  // namespace

    void StressCrowdComponent::OnAttached() {
        SubscribeInScene<SceneEvents::SceneUpdateEvent, &StressCrowdComponent::OnUpdate>(this);
    }

    void StressCrowdComponent::OnUpdate(const SceneEvents::SceneUpdateEvent& /*event*/) {
        const StressContext* const context = FindStressContext(GetScene());
        if (context == nullptr || context->GetState().Version() == _builtVersion) {
            return;
        }
        if (_builtVersion == 0) {
            if (context->GetSettings().noShadow) {
                DropShadow();
            }
            if (context->GetSettings().noCulling) {
                DropCulling();
            }
            ApplyPost(context->GetSettings().post);
            if (context->GetSettings().lod) {
                _model = _lodModel;
            }
        }
        _builtVersion = context->GetState().Version();
        Rebuild(context->GetState().GetCount());
    }

    void StressCrowdComponent::Rebuild(uint32_t count) {
        while (_characters.size() > count) {
            GetNode().RemoveChild(_characters.back().node.Get());
            _characters.pop_back();
        }
        // The grid follows the count, so the ones that stay move
        for (uint32_t i = 0; i < _characters.size(); ++i) {
            Place(*_characters[i].transform, PlaceCharacter(i, count));
        }
        _characters.reserve(count);
        while (_characters.size() < count) {
            Spawn(static_cast<uint32_t>(_characters.size()), count);
        }
    }

    void StressCrowdComponent::Spawn(uint32_t index, uint32_t count) {
        const CrowdPlacement placement = PlaceCharacter(index, count);
        Character character;
        character.node = GetNode().AddChild(CrowdNames::character);
        character.transform = New<TransformComponent>();
        Place(*character.transform, placement);
        character.transform->SetRotation(Quat::FromAxisAngle(Vec3{0.0f, 1.0f, 0.0f}, placement.heading));
        character.node->AddComponent(character.transform);

        const auto renderer = New<ModelRendererComponent>();
        renderer->_model = _model;
        character.node->AddComponent(renderer);

        const auto animator = New<AnimatorComponent>();
        animator->_clip = placement.walks ? PoolString(CrowdNames::walk) : PoolString(CrowdNames::idle);
        animator->_speed = placement.speed;
        if (placement.waves) {
            AnimatorLayer layer;
            layer.name = CrowdNames::upperBody;
            layer.joints.push_back(CrowdNames::spine);
            layer.clip = CrowdNames::wave;
            layer.speed = placement.speed;
            animator->_layers.push_back(std::move(layer));
        }
        character.node->AddComponent(animator);
        // Does nothing for a model that failed to load, which the loader has said
        animator->SetTime(placement.startTime);
        if (placement.waves) {
            animator->SetTime(placement.startTime, CrowdNames::upperBody);
        }
        _characters.push_back(std::move(character));
    }

    void StressCrowdComponent::DropCulling() {
        // The system is there: the camera of the scene file made it
        if (SceneSpatialSystem* const spatial = GetScene().FindSystem<SceneSpatialSystem>()) {
            spatial->SetCullingEnabled(false);
        }
    }

    void StressCrowdComponent::ApplyPost(const StressPost& post) {
        if (!post.tonemap) {
            return;  // no step: the camera keeps what the scene file says
        }
        const PostSettings settings = MakePostSettings(post);
        // As in DropCulling(), the system is there. The view is not a field of a camera
        if (SceneSpatialSystem* const spatial = GetScene().FindSystem<SceneSpatialSystem>()) {
            spatial->SetPostView(settings.view);
        }
        for (const auto& node : GetScene().GetRootNode().GetChildren()) {
            if (const auto camera = node->GetComponent<Camera3DComponent>()) {
                camera->_tonemap = settings.tonemap;
                camera->_exposure = settings.exposure;
                camera->_bloomStrength = settings.bloom.strength;
                camera->_bloomThreshold = settings.bloom.threshold;
                camera->_bloomKnee = settings.bloom.knee;
                camera->_bloomLevels = settings.bloom.levels;
                camera->_fxaa = settings.ldr.fxaa;
                camera->_lutTexture = post.lut ? _lut : PoolString();
                camera->_lutStrength = settings.ldr.grade.strength;
                camera->_vignetteStrength = settings.ldr.vignette.strength;
                camera->_vignetteRadius = settings.ldr.vignette.radius;
            }
        }
    }

    void StressCrowdComponent::DropShadow() {
        for (const auto& node : GetScene().GetRootNode().GetChildren()) {
            if (const auto light = node->GetComponent<DirectionalLightComponent>()) {
                light->_castShadow = false;
            }
        }
    }

}  // namespace BECore::Stress
