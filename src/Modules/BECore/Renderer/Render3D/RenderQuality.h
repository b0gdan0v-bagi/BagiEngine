#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Renderer/Render3D/AmbientOcclusion.h>
#include <BECore/Renderer/Render3D/Lighting.h>
#include <BECore/Renderer/Render3D/PostSettings.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <cstdint>

namespace BECore {

    struct Scene3D;

    /// How much of what a 3D scene asks for is drawn, for a stronger or a weaker device
    CORE_ENUM(QualityLevel, uint8_t, Low, Medium, High)

    /// The kinds of device that each have a default level
    CORE_ENUM(RenderPlatform, uint8_t, Desktop, Android, Ios, Web)

    /**
     * @brief The most that one level draws; the defaults limit nothing.
     *
     * The one place where an effect added later (texture size, ...) gets its limit, beside its line in ApplyRenderQuality() and its
     * values in config/RenderQualityConfig.xml. `_modelLodSkip` has no line there: SceneSpatialSystem::Fill() applies it as it appends the models.
     */
    struct RenderQualityLimits {
        BE_CLASS(RenderQualityLimits)

        BE_REFLECT_FIELD bool _shadows = true;
        BE_REFLECT_FIELD BE_FIELD_ATTRS(range(1, 4)) uint32_t _shadowCascades = kMaxShadowCascades;  ///< of a shadow that has cascades
        BE_REFLECT_FIELD float _shadowDistance = 0.0f;    ///< world units of view depth, of a cascaded shadow and of every instance set (under a box shadow too); 0: no limit
        BE_REFLECT_FIELD uint32_t _shadowResolution = 0;  ///< texels along a side of the shadow map; 0: no limit
        BE_REFLECT_FIELD bool _bloom = true;
        BE_REFLECT_FIELD BE_FIELD_ATTRS(range(1, 8)) uint32_t _bloomLevels = kMaxBloomLevels;
        BE_REFLECT_FIELD bool _fxaa = true;
        BE_REFLECT_FIELD bool _grade = true;
        BE_REFLECT_FIELD bool _vignette = true;
        BE_REFLECT_FIELD BE_FIELD_ATTRS(range(0, 1)) float _instanceDensity = 1.0f;  ///< the most of InstanceSet::density
        BE_REFLECT_FIELD BE_FIELD_ATTRS(range(0, 1)) float _renderScale = 1.0f;      ///< the most of Scene3D::renderScale; 0 or 1: no limit
        BE_REFLECT_FIELD uint32_t _anisotropy = 0;                                   ///< the most of Scene3D::anisotropy; 0: no limit
        BE_REFLECT_FIELD bool _ambientOcclusion = true;
        BE_REFLECT_FIELD AmbientOcclusionQuality _ambientOcclusionQuality = AmbientOcclusionQuality::High;  ///< the most of AmbientOcclusionSettings::quality
        BE_REFLECT_FIELD bool _depthOfField = true;
        BE_REFLECT_FIELD bool _temporalAa = true;  ///< PostSettings::taa
        BE_REFLECT_FIELD bool _motionBlur = true;
        BE_REFLECT_FIELD bool _screenReflections = true;
        BE_REFLECT_FIELD bool _fullTerrainDetiling = true;                        ///< Scene3D::fullTerrainDetiling
        BE_REFLECT_FIELD BE_FIELD_ATTRS(range(0, 5)) uint32_t _modelLodSkip = 0;  ///< the finest levels of detail of models that are not drawn
    };

    // The generator reads `range` from the source text, so the bounds are literals: keep them the constants
    static_assert(kMaxShadowCascades == 4, "the range of RenderQualityLimits::_shadowCascades spells kMaxShadowCascades");
    static_assert(kMaxBloomLevels == 8, "the range of RenderQualityLimits::_bloomLevels spells kMaxBloomLevels");

    /**
     * @brief The root of config/RenderQualityConfig.xml, which an app's file replaces whole: the default level of each platform, and the limits of
     * the levels as child elements `<low/>`, `<medium/>`, `<high/>`.
     */
    struct RenderQualitySettings {
        BE_CLASS(RenderQualitySettings)

        BE_REFLECT_FIELD QualityLevel _desktop = QualityLevel::High;
        BE_REFLECT_FIELD QualityLevel _android = QualityLevel::High;
        BE_REFLECT_FIELD QualityLevel _ios = QualityLevel::High;
        BE_REFLECT_FIELD QualityLevel _web = QualityLevel::High;
        BE_REFLECT_FIELD RenderQualityLimits _low;
        BE_REFLECT_FIELD RenderQualityLimits _medium;
        BE_REFLECT_FIELD RenderQualityLimits _high;

        [[nodiscard]] QualityLevel DefaultLevel(RenderPlatform platform) const;
        [[nodiscard]] const RenderQualityLimits& LimitsOf(QualityLevel level) const;
    };

    /// The running quality level of the 3D picture. Main thread only
    class RenderQuality {
    public:
        /// Reads the config `RenderQualityConfig` (missing: the defaults of RenderQualitySettings) and takes the default level of this platform
        void Initialize();
        void Initialize(RenderQualitySettings settings);

        [[nodiscard]] QualityLevel GetLevel() const {
            return _level;
        }

        /// A level other than the current one asks for a frame, since the picture shown was drawn without it
        void SetLevel(QualityLevel level);

        [[nodiscard]] QualityLevel GetDefaultLevel() const;

        [[nodiscard]] QualityLevel GetDefaultLevel(RenderPlatform platform) const {
            return _settings.DefaultLevel(platform);
        }

        /**
         * @brief Draws with the limits of another level, as a look at what another device shows; an empty @p level ends it.
         *
         * The app does not see it: GetLevel() stays, and SetLevel() does not end it. It is kept in memory alone.
         */
        void SetPreview(Optional<QualityLevel> level);

        [[nodiscard]] Optional<QualityLevel> GetPreview() const {
            return _preview;
        }

        /// The level the picture is drawn at: the preview's while there is one
        [[nodiscard]] QualityLevel GetShownLevel() const {
            return _preview.value_or(_level);
        }

        /// The limits of the shown level
        [[nodiscard]] const RenderQualityLimits& GetLimits() const {
            return _settings.LimitsOf(GetShownLevel());
        }

    private:
        RenderQualitySettings _settings;
        QualityLevel _level = QualityLevel::High;
        Optional<QualityLevel> _preview;
    };

    /// The name of a level for the control API and scripts: `low`, `medium` or `high`
    [[nodiscard]] PoolString QualityLevelName(QualityLevel level);

    /// The level of a name that QualityLevelName() gives; nothing for any other text. Interns nothing
    [[nodiscard]] Optional<QualityLevel> FindQualityLevel(StringView name);

    /// Lowers what @p scene asks for to what @p limits allow; never raises a value and allocates nothing
    void ApplyRenderQuality(const RenderQualityLimits& limits, Scene3D& scene);

}  // namespace BECore
