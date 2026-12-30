#pragma once

#include <BECore/Math/Angles.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/Reflection/ObjectRef.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Renderer/Render3D/AmbientOcclusion.h>
#include <BECore/Renderer/Render3D/Camera3D.h>
#include <BECore/Renderer/Render3D/PostSettings.h>
#include <BECore/Renderer/Render3D/ScreenReflections.h>
#include <BECore/Renderer/TextureSampling.h>
#include <BECore/Scene/IComponent.h>
#include <BECore/Scene/Spatial/SpatialRegistration.h>

namespace BECore {

    /// The eye of the 3D pass of a scene, placed and turned by its node (`Scene/Spatial/CLAUDE.md`)
    class Camera3DComponent : public IComponent {
        BE_CLASS(Camera3DComponent, ICON = camera, CATEGORY = render)
    public:
        Camera3DComponent() = default;
        ~Camera3DComponent() override = default;

        bool HasOnDraw() const override {
            return false;
        }
        bool IsSpatial() const override {
            return true;
        }
        void OnAttached() override;
        void OnDetached() override;

        /// At the node's place in the world, looking along its -Z with its +Y up. Needs a node
        BE_CPP_ONLY("engine: SceneSpatialSystem") [[nodiscard]] Camera3D MakeCamera() const;

        /// What follows the 3D pass of this camera (`Scene3D::post`), but for what the system fills in: `ldr.grade.lut` (the camera holds only the
        /// path of the strip, the texture needs the renderer and is lost with the device) and the focus distance that `_dofFocusNode` gives
        BE_CPP_ONLY("engine: SceneSpatialSystem") [[nodiscard]] PostSettings MakePostSettings() const {
            PostSettings settings{_tonemap, _exposure, BloomSettings{_bloomStrength, _bloomThreshold, _bloomKnee, _bloomLevels}};
            settings.ldr.fxaa = _fxaa;
            settings.ldr.grade.strength = _lutStrength;
            settings.ldr.vignette = VignetteSettings{_vignetteStrength, _vignetteRadius};
            settings.depthOfField = DepthOfFieldSettings{_dofAperture, _dofFocusDistance, _dofMaxBlur};
            settings.taa = TemporalAaSettings{_taa, _taaSharpness};
            settings.motionBlur = MotionBlurSettings{_motionBlurStrength, _motionBlurMaxLength};
            return settings;
        }

        BE_CPP_ONLY("engine: SceneSpatialSystem") [[nodiscard]] AmbientOcclusionSettings MakeAmbientOcclusionSettings() const {
            return {_ambientOcclusionStrength, _ambientOcclusionRadius, _ambientOcclusionQuality};
        }

        BE_CPP_ONLY("engine: SceneSpatialSystem") [[nodiscard]] ScreenReflectionSettings MakeScreenReflectionSettings() const {
            return {_screenReflectionStrength, _screenReflectionMaxRoughness, _screenReflectionMaxDistance, _screenReflectionThickness};
        }

        /// Forgets the pictures drawn before, as after a teleport: what the temporal anti-aliasing gathered of them is not blended into the next one. A camera
        /// with motion blur needs it too, with or without `_taa`, else a teleport draws a streak across the picture
        BE_FUNCTION void CutHistory() {
            ++_historyCuts;
        }

        /// Grows at every CutHistory()
        BE_CPP_ONLY("engine: SceneSpatialSystem") [[nodiscard]] uint32_t GetHistoryCuts() const {
            return _historyCuts;
        }

        [[deprecated("use kDegreesToRadians")]] static constexpr float kRadiansPerDegree = kDegreesToRadians;

        BE_REFLECT_FIELD float _fovYDegrees = Camera3D::kDefaultFovYRadians / kDegreesToRadians;  ///< full vertical angle, between 0 and 180
        BE_REFLECT_FIELD float _nearPlane = Camera3D::kDefaultNearPlane;                          ///< above 0
        BE_REFLECT_FIELD float _farPlane = Camera3D::kDefaultFarPlane;                            ///< above the near plane

        /// The curve of the HDR target; `None` draws the pass straight into the output, as before the field existed
        BE_REFLECT_FIELD Tonemap _tonemap = Tonemap::None;
        /// A factor of the linear colour before the tonemap, above 0 (a camera without a tonemap does not read it)
        BE_REFLECT_FIELD float _exposure = 1.0f;
        /// A factor of the halo of what is brighter than the threshold, added before the tonemap; 0 is off (a camera without a tonemap does not read it)
        BE_REFLECT_FIELD float _bloomStrength = 0.0f;
        /// Linear light: what is darker adds nothing to the halo
        BE_REFLECT_FIELD float _bloomThreshold = 1.0f;
        /// 0 to 1: the width of the soft transition below the threshold, as a share of it
        BE_REFLECT_FIELD float _bloomKnee = 0.5f;
        /// 1 to 8: each level doubles the radius of the halo (the chain makes fewer on a small output)
        BE_REFLECT_FIELD uint32_t _bloomLevels = 5;
        /// Smooths the edges of the tonemapped picture, after the grade (a camera without a tonemap does not read it)
        BE_REFLECT_FIELD bool _fxaa = false;
        /// The strip of a colour lookup table, N x N x N colours as N slices of N x N side by side (`Scene/Spatial/CLAUDE.md`); empty is no grading (a camera without a tonemap does not read it)
        BE_REFLECT_FIELD BE_FIELD_ATTRS(asset(Texture)) PoolString _lutTexture;
        /// 0 to 1: how much of the table's colour replaces the picture's (a camera without a tonemap does not read it)
        BE_REFLECT_FIELD float _lutStrength = 1.0f;
        /// 0 to 1: how dark the corners get; 0 is off (a camera without a tonemap does not read it)
        BE_REFLECT_FIELD float _vignetteStrength = 0.0f;
        /// 0 to 1: where the darkening starts, as a share of the distance from the centre to the corner (a camera without a tonemap does not read it)
        BE_REFLECT_FIELD float _vignetteRadius = 0.5f;
        /// Anisotropic filtering of the textures of meshes, for a surface seen at a low angle such as a road; 1 is off. The device and the
        /// quality level may allow less (`Scene3D::anisotropy`)
        BE_REFLECT_FIELD BE_FIELD_ATTRS(range(1, 16)) uint32_t _anisotropy = 1;
        /// 0 to 1: how much of the ambient light nearby geometry keeps from a point; 0 is off. Needs no tonemap
        BE_REFLECT_FIELD BE_FIELD_ATTRS(range(0, 1)) float _ambientOcclusionStrength = 0.0f;
        /// World units: how far geometry occludes; not above 0 is off
        BE_REFLECT_FIELD float _ambientOcclusionRadius = 0.5f;
        /// How finely it is worked out; the quality level may allow less
        BE_REFLECT_FIELD AmbientOcclusionQuality _ambientOcclusionQuality = AmbientOcclusionQuality::Medium;
        /// Depth of field: the diameter of the lens in world units, a wider one blurs more; 0 is off (a camera without a tonemap does not read it)
        BE_REFLECT_FIELD float _dofAperture = 0.0f;
        /// The view depth of the plane that is sharp, in world units, above 0; read while `dofFocusNode` gives none
        BE_REFLECT_FIELD float _dofFocusDistance = 10.0f;
        /// The node the focus follows: its depth along the view is the focus distance. Empty, or a node that is not in front of the camera, leaves `dofFocusDistance`
        BE_REFLECT_FIELD NodeRef _dofFocusNode;
        /// The largest radius of the blur, as a share of the picture's height; more than `kMaxDepthOfFieldBlur` is cut to it
        BE_REFLECT_FIELD float _dofMaxBlur = 0.02f;
        /// Anti-aliasing over time, for edges and thin things that shimmer in motion (a camera without a tonemap does not read it)
        BE_REFLECT_FIELD bool _taa = false;
        /// 0 to 1: how much of the softness the anti-aliasing adds is sharpened back
        BE_REFLECT_FIELD BE_FIELD_ATTRS(range(0, 1)) float _taaSharpness = 0.25f;
        /// Motion blur: the share of 1/60 s the shutter is open, so what moved on screen leaves a streak; 0 is off (a camera without a tonemap does not read it)
        BE_REFLECT_FIELD float _motionBlurStrength = 0.0f;
        /// The longest streak of the motion blur, as a share of the picture's height; more than `kMaxMotionBlurLength` is cut to it
        BE_REFLECT_FIELD float _motionBlurMaxLength = 0.05f;
        /// Screen-space reflections: how much of what a smooth opaque surface finds on screen replaces the environment in it; 0 is off (a camera
        /// without a tonemap does not read it)
        BE_REFLECT_FIELD BE_FIELD_ATTRS(range(0, 1)) float _screenReflectionStrength = 0.0f;
        /// A surface rougher than this shows the environment alone
        BE_REFLECT_FIELD BE_FIELD_ATTRS(range(0, 1)) float _screenReflectionMaxRoughness = 0.4f;
        /// The longest reflected ray, in world units, above 0
        BE_REFLECT_FIELD float _screenReflectionMaxDistance = 50.0f;
        /// How far behind what the camera sees a ray may pass and still hit it, in world units, above 0
        BE_REFLECT_FIELD float _screenReflectionThickness = 0.5f;

    private:
        SpatialRegistration _registration;
        uint32_t _historyCuts = 0;
    };

    // The generator reads `range` from the source text, so the bound is a literal
    static_assert(kMaxTextureAnisotropy == 16, "the range of Camera3DComponent::_anisotropy spells kMaxTextureAnisotropy");

}  // namespace BECore
