#include "StressViewFlags.h"

#include <BECore/Scene/Scene.h>
#include <BECore/Scene/Spatial/Camera3DComponent.h>
#include <BECore/Scene/Spatial/DirectionalLightComponent.h>
#include <BECore/Scene/Spatial/SceneSpatialSystem.h>
#include <Stress/StressPost.h>
#include <Stress/StressSettings.h>

namespace BECore::Stress {

    namespace {

        void DropShadow(Scene& scene) {
            for (const auto& node : scene.GetRootNode().GetChildren()) {
                if (const auto light = node->GetComponent<DirectionalLightComponent>()) {
                    light->_castShadow = false;
                }
            }
        }

        void DropCulling(Scene& scene) {
            if (SceneSpatialSystem* const spatial = scene.FindSystem<SceneSpatialSystem>()) {
                spatial->SetCullingEnabled(false);
            }
        }

        void ApplyAmbientOcclusion(Scene& scene, Optional<AmbientOcclusionQuality> quality) {
            if (!quality) {
                return;  // no flag: the camera keeps what the scene file says
            }
            const AmbientOcclusionSettings settings = MakeAmbientOcclusionSettings(quality);
            for (const auto& node : scene.GetRootNode().GetChildren()) {
                if (const auto camera = node->GetComponent<Camera3DComponent>()) {
                    camera->_ambientOcclusionStrength = settings.strength;
                    camera->_ambientOcclusionRadius = settings.radius;
                    camera->_ambientOcclusionQuality = settings.quality;
                }
            }
        }

        void ApplyPost(Scene& scene, const StressPost& post, PoolString gradeLut) {
            if (!post.tonemap) {
                return;  // no step: the camera keeps what the scene file says
            }
            const PostSettings settings = MakePostSettings(post);
            const ScreenReflectionSettings reflections = MakeScreenReflectionSettings(post);
            // The view is not a field of a camera
            if (SceneSpatialSystem* const spatial = scene.FindSystem<SceneSpatialSystem>()) {
                spatial->SetPostView(settings.view);
            }
            for (const auto& node : scene.GetRootNode().GetChildren()) {
                if (const auto camera = node->GetComponent<Camera3DComponent>()) {
                    camera->_tonemap = settings.tonemap;
                    camera->_exposure = settings.exposure;
                    camera->_bloomStrength = settings.bloom.strength;
                    camera->_bloomThreshold = settings.bloom.threshold;
                    camera->_bloomKnee = settings.bloom.knee;
                    camera->_bloomLevels = settings.bloom.levels;
                    camera->_fxaa = settings.ldr.fxaa;
                    camera->_lutTexture = post.lut ? gradeLut : PoolString();
                    camera->_lutStrength = settings.ldr.grade.strength;
                    camera->_vignetteStrength = settings.ldr.vignette.strength;
                    camera->_vignetteRadius = settings.ldr.vignette.radius;
                    camera->_dofAperture = settings.depthOfField.aperture;
                    camera->_dofFocusDistance = settings.depthOfField.focusDistance;
                    camera->_dofMaxBlur = settings.depthOfField.maxBlur;
                    camera->_taa = settings.taa.enabled;
                    camera->_taaSharpness = settings.taa.sharpness;
                    camera->_motionBlurStrength = settings.motionBlur.strength;
                    camera->_motionBlurMaxLength = settings.motionBlur.maxLength;
                    camera->_screenReflectionStrength = reflections.strength;
                    camera->_screenReflectionMaxRoughness = reflections.maxRoughness;
                    camera->_screenReflectionMaxDistance = reflections.maxDistance;
                    camera->_screenReflectionThickness = reflections.thickness;
                }
            }
        }

    }  // namespace

    void ApplyStressViewFlags(Scene& scene, const StressSettings& settings, PoolString gradeLut) {
        if (settings.noShadow) {
            DropShadow(scene);
        }
        if (settings.noCulling) {
            DropCulling(scene);
        }
        ApplyPost(scene, settings.post, gradeLut);
        ApplyAmbientOcclusion(scene, settings.ambientOcclusion);
    }

}  // namespace BECore::Stress
