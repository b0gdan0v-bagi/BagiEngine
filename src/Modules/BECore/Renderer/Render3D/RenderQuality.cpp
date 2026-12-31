#include "RenderQuality.h"

#include <BECore/Config/ConfigManager.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Reflection/OpenDeserializer.h>
#include <BECore/Renderer/Render3D/Scene3D.h>
#include <BECore/Renderer/Render3D/UpscalePass.h>
#include <BECore/Time/FrameDemand.h>
#include <Generated/RenderQuality.gen.hpp>
#include <SDL3/SDL_platform_defines.h>
#include <cmath>

namespace BECore {

    namespace {

        constexpr StringView kConfigName = "RenderQualityConfig";

#if defined(SDL_PLATFORM_ANDROID)
        constexpr RenderPlatform kBuildPlatform = RenderPlatform::Android;
#elif defined(SDL_PLATFORM_IOS)
        constexpr RenderPlatform kBuildPlatform = RenderPlatform::Ios;
#elif defined(SDL_PLATFORM_EMSCRIPTEN)
        constexpr RenderPlatform kBuildPlatform = RenderPlatform::Web;
#else
        constexpr RenderPlatform kBuildPlatform = RenderPlatform::Desktop;
#endif

        /// The names of the levels for the control API and scripts
        struct LevelNames {
            static constexpr auto low = "low"_intern;
            static constexpr auto medium = "medium"_intern;
            static constexpr auto high = "high"_intern;
        };

        void LimitShadow(const RenderQualityLimits& limits, float nearPlane, DirectionalShadow& shadow) {
            // Cascaded stays cascaded and the box form stays the box form: the two cover different things
            if (shadow.cascades > 0) {
                shadow.cascades = std::min(shadow.cascades, std::max(limits._shadowCascades, 1u));
                // A distance the renderer refuses is left as it is, so a level never turns such a shadow into a drawn one
                if (limits._shadowDistance > 0.0f && limits._shadowDistance > nearPlane && std::isfinite(shadow.distance)) {
                    shadow.distance = std::min(shadow.distance, limits._shadowDistance);
                }
            }
            if (limits._shadowResolution > 0 && shadow.resolution > limits._shadowResolution) {
                if (shadow.cascades == 0) {
                    // The texel of the box grows, and the bias that was enough for the finer one would stripe lit surfaces; with cascades the fit
                    // raises the bias itself
                    shadow.bias *= static_cast<float>(shadow.resolution) / static_cast<float>(limits._shadowResolution);
                }
                shadow.resolution = limits._shadowResolution;
            }
        }

        void LimitPost(const RenderQualityLimits& limits, PostSettings& post) {
            if (limits._bloom) {
                post.bloom.levels = std::min(post.bloom.levels, std::max(limits._bloomLevels, 1u));
            } else {
                post.bloom.strength = 0.0f;
            }
            if (!limits._fxaa) {
                post.ldr.fxaa = false;
            }
            if (!limits._grade) {
                post.ldr.grade.strength = 0.0f;
            }
            if (!limits._vignette) {
                post.ldr.vignette.strength = 0.0f;
            }
            if (!limits._depthOfField) {
                post.depthOfField.aperture = 0.0f;
            }
            if (!limits._temporalAa) {
                post.taa.enabled = false;
            }
            if (!limits._motionBlur) {
                post.motionBlur.strength = 0.0f;
            }
        }

        void LimitAmbientOcclusion(const RenderQualityLimits& limits, AmbientOcclusionSettings& occlusion) {
            if (!limits._ambientOcclusion) {
                occlusion.strength = 0.0f;
            }
            // The qualities are declared from the cheapest up
            occlusion.quality = std::min(occlusion.quality, limits._ambientOcclusionQuality);
        }

        void LimitInstanceSet(const RenderQualityLimits& limits, InstanceSet& set) {
            if (set.thinByQuality) {
                const float density = std::isnan(set.density) ? 1.0f : set.density;
                set.density = std::min(density, limits._instanceDensity);
            }
            if (limits._shadowDistance > 0.0f) {
                set.shadowDistance = std::min(set.shadowDistance, limits._shadowDistance);
            }
        }

    }  // namespace

    QualityLevel RenderQualitySettings::DefaultLevel(RenderPlatform platform) const {
        // No default: a new platform is a -Wswitch warning here
        switch (platform) {
            case RenderPlatform::Desktop:
                return _desktop;
            case RenderPlatform::Android:
                return _android;
            case RenderPlatform::Ios:
                return _ios;
            case RenderPlatform::Web:
                return _web;
        }
        return _desktop;
    }

    const RenderQualityLimits& RenderQualitySettings::LimitsOf(QualityLevel level) const {
        switch (level) {
            case QualityLevel::Low:
                return _low;
            case QualityLevel::Medium:
                return _medium;
            case QualityLevel::High:
                return _high;
        }
        return _high;
    }

    void RenderQuality::Initialize() {
        RenderQualitySettings settings;
        if (auto deserializer = CoreManager::GetConfigManager().CreateDeserializer(kConfigName)) {
            settings.Deserialize(*deserializer);
            deserializer->FinishLoad();
            LogDeserializeErrors(kConfigName, *deserializer);
        }
        Initialize(std::move(settings));
    }

    void RenderQuality::Initialize(RenderQualitySettings settings) {
        _settings = std::move(settings);
        _level = GetDefaultLevel();
        _preview.reset();
    }

    void RenderQuality::SetLevel(QualityLevel level) {
        if (level == _level) {
            return;
        }
        _level = level;
        CoreManager::GetFrameDemand().Request();
    }

    void RenderQuality::SetPreview(Optional<QualityLevel> level) {
        if (level == _preview) {
            return;
        }
        _preview = level;
        CoreManager::GetFrameDemand().Request();
    }

    QualityLevel RenderQuality::GetDefaultLevel() const {
        return _settings.DefaultLevel(kBuildPlatform);
    }

    PoolString QualityLevelName(QualityLevel level) {
        switch (level) {
            case QualityLevel::Low:
                return LevelNames::low;
            case QualityLevel::Medium:
                return LevelNames::medium;
            case QualityLevel::High:
                return LevelNames::high;
        }
        return LevelNames::high;
    }

    Optional<QualityLevel> FindQualityLevel(StringView name) {
        for (const QualityLevel level : EnumUtils<QualityLevel>::Values()) {
            if (name == QualityLevelName(level).ToStringView()) {
                return level;
            }
        }
        return std::nullopt;
    }

    void ApplyRenderQuality(const RenderQualityLimits& limits, Scene3D& scene) {
        if (!limits._shadows) {
            scene.light.shadow.reset();
        } else if (scene.light.shadow) {
            LimitShadow(limits, scene.camera.nearPlane, *scene.light.shadow);
        }
        LimitPost(limits, scene.post);
        LimitAmbientOcclusion(limits, scene.ambientOcclusion);
        if (!limits._screenReflections) {
            scene.screenReflections.strength = 0.0f;
        }
        if (!limits._fullTerrainDetiling) {
            scene.fullTerrainDetiling = false;
        }
        for (InstanceSet& set : scene.instanceSets) {
            LimitInstanceSet(limits, set);
        }
        if (UpscalePass::IsScaled(limits._renderScale)) {
            // Every value the renderer draws at the whole size is one the limit lowers, a 0 or a NaN included
            const float asked = UpscalePass::IsScaled(scene.renderScale) ? scene.renderScale : 1.0f;
            scene.renderScale = std::min(asked, limits._renderScale);
        }
        if (limits._anisotropy != 0) {
            scene.anisotropy = std::min(scene.anisotropy, limits._anisotropy);
        }
    }

}  // namespace BECore
