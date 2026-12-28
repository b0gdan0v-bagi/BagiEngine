#pragma once

#include <BECore/Math/Color.h>
#include <BECore/Math/Mat4.h>
#include <BECore/Math/Vec2.h>
#include <BECore/Math/Vec3.h>
#include <BECore/Math/Vec4.h>
#include <BECore/Renderer/Gpu/GpuTypes.h>
#include <BECore/Renderer/Render3D/EnvironmentShading.h>
#include <BECore/Renderer/Render3D/Lighting.h>
#include <BECore/Renderer/Render3D/LodFade.h>
#include <BECore/Renderer/Render3D/SceneDepth.h>
#include <BECore/Types/Types.h>
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <type_traits>

namespace BECore {

    /// ConstantsSlot::Frame of the single-draw lit pipeline (a caller's own draw; Lambert alone) and the head of the Frame block of every lit pipeline.
    /// The bytes go to the device as they are; the Slang shader declares the same fields in the same order.
    struct FrameConstants {
        Mat4 viewProjection;  ///< projection * view of the camera
        Vec4 lightDirection;  ///< unit, world space, pointing TO the light (the opposite of the way it travels); w = 0
        Vec4 lightColor;      ///< linear rgb times the intensity; w = 1
        Vec4 ambientColor;    ///< linear rgb times the intensity; w = 1
    };

    /// ConstantsSlot::Draw of the single-draw pipelines: what one instance owns. For a caller's own draw; Renderer3D::Render() never fills it
    struct DrawConstants {
        Mat4 model;  ///< model to world
        Vec4 tint;   ///< linear rgb and the alpha as 0 to 1
    };

    /// ConstantsSlot::Frame of the depth-only pipeline that draws a shadow map; its Draw block is DrawConstants, of which the shader reads the model
    struct ShadowPassConstants {
        Mat4 lightViewProjection;  ///< projection * view of the light
    };

    /// ConstantsSlot::Frame of the depth-only pipelines that bend their casters (`ShadowDepth3DWindInstanced`, `ShadowDepth3DCutoutInstanced`,
    /// `ShadowDepth3DFadeInstanced`)
    struct ShadowPassWindConstants {
        Mat4 lightViewProjection;  ///< as in ShadowPassConstants, which these begin with
        Vec4 wind;                 ///< WindConstants::wind
        Vec4 windPhase;            ///< WindConstants::windPhase
    };

    /// ConstantsSlot::Frame of the shadowed lit pipeline (the shader `Lit3DShadowed`); its Draw block is DrawConstants
    struct ShadowedFrameConstants {
        FrameConstants lit;
        Mat4 lightViewProjection;  ///< the one the shadow map was drawn with; with cascades ShadowCascades::base
        /// x: one texel of the map in UV, with cascades of the map of one of them; y: the depth bias in map depth units, which the shader grows
        /// with the slope (0 with cascades, which have their own); z: how many cascades, 0 for the one map of the fixed box; w: not read
        Vec4 shadowParams;
    };

    /// ConstantsSlot::Frame of the tonemap pipelines (the shaders `TonemapAces`, `TonemapAgx`): one row, as a Frame block is a multiple of 16 bytes
    struct TonemapConstants {
        float exposure = 1.0f;  ///< a factor of the linear colour of the HDR target
        Array<float, 3> padding{};
    };

    /// What a shader needs to read a depth texture: the struct of that name of `config/shaders/SceneDepth.slangh`, for a Frame block to hold, and
    /// the whole Frame block of the depth views (`SceneDepthView`, `SceneNormalView`)
    struct SceneDepthConstants {
        float nearPlane = 0.0f;    ///< of the camera that wrote the depth, as SceneDepth has it
        float farPlane = 1.0f;     ///< the same
        float tanHalfFovY = 1.0f;  ///< the same
        float aspect = 1.0f;       ///< the same
        Vec2 texelSize;            ///< one texel of the depth texture in UV
        Array<float, 2> padding{};
    };

    /// The constants of @p depth, whose texture is @p width x @p height texels
    [[nodiscard]] inline SceneDepthConstants MakeSceneDepthConstants(const SceneDepth& depth, uint32_t width, uint32_t height) {
        return {depth.nearPlane, depth.farPlane, depth.tanHalfFovY, depth.aspect, Vec2{1.0f / static_cast<float>(width), 1.0f / static_cast<float>(height)}, {}};
    }

    /// ConstantsSlot::Frame of the pipeline `CameraMotion`
    struct CameraMotionConstants {
        Mat4 previousFromView;       ///< from the view space of this picture to the clip space of the previous one (PreviousFromView())
        SceneDepthConstants camera;  ///< of the depth the lit pass wrote, its texel size included
        Vec4 jitter;                 ///< xy: how far the lit pass drew from where it would without jitter, as a share of the picture
    };
    static_assert(sizeof(CameraMotionConstants) == 112 && offsetof(CameraMotionConstants, jitter) == 96, "the layout of the CameraMotion shader's Frame block");
    static_assert(std::is_standard_layout_v<CameraMotionConstants> && std::is_trivially_copyable_v<CameraMotionConstants>, "the bytes are copied to the device");

    /// ConstantsSlot::Frame of the pipelines `ObjectMotion` and `ObjectMotionSkinned`
    struct ObjectMotionConstants {
        Mat4 viewProjection;          ///< of this picture as the lit pass drew it
        Mat4 currentViewProjection;   ///< the same without jitter
        Mat4 previousViewProjection;  ///< of the previous moment, without jitter
        SceneDepthConstants camera;   ///< of the depth the lit pass wrote, its texel size included
    };
    static_assert(sizeof(ObjectMotionConstants) == 224 && offsetof(ObjectMotionConstants, camera) == 192, "the layout of the ObjectMotion shader's Frame block");
    static_assert(std::is_standard_layout_v<ObjectMotionConstants> && std::is_trivially_copyable_v<ObjectMotionConstants>, "the bytes are copied to the device");

    /// ConstantsSlot::Frame of the pipeline `ObjectMotionWind`, which draws the groups of the instance sets that bend
    struct WindMotionConstants {
        ObjectMotionConstants object;  ///< what `ObjectMotion` takes, which these begin with
        Vec4 wind;                     ///< WindConstants::wind
        Vec4 windPhase;                ///< WindConstants::windPhase
        Vec4 previousWind;             ///< those of the previous moment
        Vec4 previousWindPhase;
    };
    static_assert(sizeof(WindMotionConstants) == 288 && offsetof(WindMotionConstants, wind) == 224, "the layout of the ObjectMotionWind shader's Frame block");
    static_assert(std::is_standard_layout_v<WindMotionConstants> && std::is_trivially_copyable_v<WindMotionConstants>, "the bytes are copied to the device");

    /// ConstantsSlot::Frame of the pipelines `MotionReactive`, `MotionReactiveSkinned` and `MotionReactiveBillboard`
    struct ReactiveMotionConstants {
        Mat4 viewProjection;         ///< of this picture as the lit pass drew it
        SceneDepthConstants camera;  ///< of the depth the lit pass wrote, its texel size included
        Vec4 cameraRight;            ///< as BillboardDrawConstants; read for the billboards alone
        Vec4 cameraUp;
    };
    static_assert(sizeof(ReactiveMotionConstants) == 128 && offsetof(ReactiveMotionConstants, camera) == 64, "the layout of the MotionReactive shaders' Frame block");
    static_assert(std::is_standard_layout_v<ReactiveMotionConstants> && std::is_trivially_copyable_v<ReactiveMotionConstants>, "the bytes are copied to the device");

    /// An element of the instance data of `ObjectMotion` and `ObjectMotionSkinned`: an instance that moved (MotionBatches)
    struct MotionInstanceData {
        Mat4 model;
        Mat4 previousModel;
        Vec4 poses;  ///< x: the first matrix of the pose in the storage block, y: that of the previous pose; 0 for a static mesh
    };
    static_assert(sizeof(MotionInstanceData) == 144 && offsetof(MotionInstanceData, previousModel) == 64 && offsetof(MotionInstanceData, poses) == 128,
                  "the instance layout of the ObjectMotion shader");
    static_assert(std::is_standard_layout_v<MotionInstanceData> && std::is_trivially_copyable_v<MotionInstanceData>, "the bytes are copied to the device");

    /// ConstantsSlot::Frame of the pipeline `TemporalResolve`
    struct TemporalResolveConstants {
        Mat4 previousFromView;       ///< as CameraMotionConstants
        SceneDepthConstants camera;  ///< of the depth the lit pass wrote, its texel size included
        Vec4 previousPlanes;         ///< x: the near plane of the previous camera, y: its far plane
        Vec4 jitter;                 ///< xy: of this picture, zw: of the previous one, as shares of the picture
        Vec4 blend;                  ///< x: the weight of this picture, y: 1 with a history, z: what a memory loses at each moment
    };
    static_assert(sizeof(TemporalResolveConstants) == 144 && offsetof(TemporalResolveConstants, previousPlanes) == 96, "the layout of the TemporalResolve shader's Frame block");
    static_assert(std::is_standard_layout_v<TemporalResolveConstants> && std::is_trivially_copyable_v<TemporalResolveConstants>, "the bytes are copied to the device");

    /// ConstantsSlot::Frame of the pipeline `TemporalSharpen`: one row
    struct TemporalSharpenConstants {
        Vec4 params;  ///< x: the sharpness, 0 to 1, zw: one texel of the history in UV
    };
    static_assert(sizeof(TemporalSharpenConstants) == 16, "the layout of the TemporalSharpen shader's Frame block");

    /// ConstantsSlot::Frame of the pipeline `SceneMotionView`: one row
    struct MotionViewConstants {
        float scale = 1.0f;  ///< a factor of the motion before it is shown around mid grey
        Array<float, 3> padding{};
    };
    static_assert(sizeof(MotionViewConstants) == 16, "the layout of the SceneMotionView shader's Frame block");

    /// ConstantsSlot::Frame of the pipelines `AmbientOcclusion` and `AmbientOcclusionBlur`; each reads what it needs of it
    struct AmbientOcclusionConstants {
        SceneDepthConstants camera;  ///< of the depth the pre-pass wrote, its texel size included
        float radius = 0.0f;         ///< world units
        float strength = 0.0f;       ///< 0 to 1
        float taps = 0.0f;           ///< a whole number: the samples around a point
        float depthStep = 1.0f;      ///< a whole number: depth texels per texel of the occlusion target along an axis
        Vec2 targetSize;             ///< of the occlusion target, in texels
        Array<float, 2> padding{};
    };
    static_assert(sizeof(AmbientOcclusionConstants) == 64 && offsetof(AmbientOcclusionConstants, radius) == 32 && offsetof(AmbientOcclusionConstants, targetSize) == 48,
                  "the layout of the ambient occlusion shaders' Frame block");
    static_assert(sizeof(AmbientOcclusionConstants) % kConstantsAlignment == 0 && std::is_standard_layout_v<AmbientOcclusionConstants> && std::is_trivially_copyable_v<AmbientOcclusionConstants>,
                  "the bytes are copied to the device");

    /// ConstantsSlot::Frame of the pipeline `BloomThreshold`: one row, as a Frame block is a multiple of 16 bytes
    struct BloomThresholdConstants {
        Vec2 texelSize;          ///< one texel of the source (the HDR target) in UV
        float threshold = 1.0f;  ///< linear light: what is brighter than this feeds the bloom
        float knee = 0.5f;       ///< linear light: the width of the soft transition below the threshold, 0 for a hard cut
    };

    /// ConstantsSlot::Frame of the pipelines `BloomDownsample` and `BloomUpsample`
    struct BloomSampleConstants {
        Vec2 texelSize;      ///< one texel of the source (the level that is read) in UV
        float scale = 1.0f;  ///< a factor of what the upsample writes; the downsample does not read it
        float padding = 0.0f;
    };

    static_assert(sizeof(BloomThresholdConstants) == 16 && sizeof(BloomSampleConstants) == 16, "the layout of the bloom shaders' Frame row");
    static_assert(std::is_standard_layout_v<BloomThresholdConstants> && std::is_trivially_copyable_v<BloomThresholdConstants> && std::is_standard_layout_v<BloomSampleConstants> &&
                      std::is_trivially_copyable_v<BloomSampleConstants>,
                  "the bytes are copied to the device");

    /// ConstantsSlot::Frame of the pipeline `ScreenReflectionDownsample`
    struct ScreenReflectionSourceConstants {
        Vec2 texelSize;  ///< one texel of the source (the picture or the level before) in UV
        Array<float, 2> padding{};
    };

    static_assert(sizeof(ScreenReflectionSourceConstants) == 16, "the layout of the Frame block of ScreenReflectionSource.slang");
    static_assert(std::is_standard_layout_v<ScreenReflectionSourceConstants> && std::is_trivially_copyable_v<ScreenReflectionSourceConstants>, "the bytes are copied to the device");

    /// ConstantsSlot::Draw of the pipelines `Lit3DReflectInstanced` (`config/shaders/ScreenReflection.slangh`), whose `Frame` is the lit pass's
    struct ScreenReflectionConstants {
        float nearPlane = 0.0f;  ///< of the camera that wrote the depth
        float farPlane = 1.0f;
        float tanHalfFovY = 1.0f;
        float strength = 0.0f;  ///< 0 to 1
        Vec2 size;              ///< of the picture, in pixels
        Vec2 texelSize;         ///< one pixel in UV
        float maxRoughness = 0.0f;
        float maxDistance = 0.0f;
        float thickness = 0.0f;
        float padding = 0.0f;
        Vec4 maps;  ///< x: 1 with a normal map, y: 1 with a metallic-roughness map
    };

    static_assert(sizeof(ScreenReflectionConstants) == 64 && offsetof(ScreenReflectionConstants, size) == 16 && offsetof(ScreenReflectionConstants, maxRoughness) == 32 &&
                      offsetof(ScreenReflectionConstants, maps) == 48,
                  "the layout of the Draw block of the reflection shader");
    static_assert(sizeof(ScreenReflectionConstants) <= kMaxDrawConstantsBytes && std::is_standard_layout_v<ScreenReflectionConstants> && std::is_trivially_copyable_v<ScreenReflectionConstants>,
                  "the bytes are copied to the device");

    /// ConstantsSlot::Frame of the four depth of field pipelines (`config/shaders/DepthOfField.slang`), one block for all of them
    struct DepthOfFieldConstants {
        SceneDepthConstants camera;  ///< its texelSize is one texel of the HDR target and of the depth, which have one size
        float farBlur = 0.0f;        ///< DepthOfFieldLens::farBlur
        float focusDistance = 1.0f;  ///< DepthOfFieldLens::focusDistance
        float maxBlur = 1.0f;        ///< DepthOfFieldLens::maxBlur, above 0
        float padding = 0.0f;
        Vec2 halfTexelSize;  ///< one texel of the half size targets in UV
        Array<float, 2> halfPadding{};
    };

    static_assert(sizeof(DepthOfFieldConstants) == 64 && offsetof(DepthOfFieldConstants, farBlur) == 32 && offsetof(DepthOfFieldConstants, halfTexelSize) == 48,
                  "the layout of the depth of field shader's Frame block");
    static_assert(std::is_standard_layout_v<DepthOfFieldConstants> && std::is_trivially_copyable_v<DepthOfFieldConstants>, "the bytes are copied to the device");

    /// ConstantsSlot::Frame of the four motion blur pipelines (`config/shaders/MotionBlur.slang`), one block for all of them
    struct MotionBlurConstants {
        SceneDepthConstants camera;  ///< its texelSize is one texel of the HDR target, the motion and the depth, which have one size
        Vec2 motionToPixels;         ///< MotionBlurShutter::motionToPixels
        float maxHalfLength = 0.0f;  ///< MotionBlurShutter::maxHalfLength
        float tileSize = 1.0f;       ///< MotionBlurShutter::tileSize
        Vec2 tileTexelSize;          ///< one texel of the targets of one texel per tile in UV
        Array<float, 2> padding{};
    };

    static_assert(sizeof(MotionBlurConstants) == 64 && offsetof(MotionBlurConstants, motionToPixels) == 32 && offsetof(MotionBlurConstants, tileTexelSize) == 48,
                  "the layout of the motion blur shader's Frame block");
    static_assert(std::is_standard_layout_v<MotionBlurConstants> && std::is_trivially_copyable_v<MotionBlurConstants>, "the bytes are copied to the device");

    /// ConstantsSlot::Frame of the pipeline `Sky`, drawn first in the lit pass: the camera as `SkyDirection` of `EnvironmentShading.h` takes it
    struct SkyConstants {
        Vec4 right;    ///< xyz: the camera's right, unit, times `tan(fovY / 2) * aspect`; w: as `LitFrameConstants::irradiance[0].w`
        Vec4 up;       ///< xyz: the camera's up, unit, times `tan(fovY / 2)`; w: as `LitFrameConstants::irradiance[1].w`
        Vec4 forward;  ///< xyz: unit, the way the camera looks
        /// x: the sky's intensity; y, z: the cosine and the sine of the environment's yaw as `LitFrameConstants::environment` carries them
        /// (the shader turns the direction by the opposite); w is not read
        Vec4 sky;
    };
    static_assert(sizeof(SkyConstants) == 64 && offsetof(SkyConstants, forward) == 32 && offsetof(SkyConstants, sky) == 48, "the layout of the Sky shader's Frame block");
    static_assert(sizeof(SkyConstants) % kConstantsAlignment == 0 && std::is_standard_layout_v<SkyConstants> && std::is_trivially_copyable_v<SkyConstants>, "the bytes are copied to the device");

    /// ConstantsSlot::Frame of the pipeline `Fxaa`: one row
    struct FxaaConstants {
        Vec2 texelSize;  ///< one texel of the picture in UV
        Array<float, 2> padding{};
    };

    /// ConstantsSlot::Frame of the pipelines `ColorGradeLut`, `ColorGradeVignette` and `ColorGradeLutVignette`: two rows
    struct GradeConstants {
        float lutSize = 0.0f;           ///< N, the side of one slice of the strip in texels; 0 for a variant without a table
        float lutStrength = 0.0f;       ///< 0 to 1: how much of the table's colour replaces the picture's
        float vignetteStrength = 0.0f;  ///< 0 to 1: how dark the corners get
        float vignetteRadius = 0.5f;    ///< 0 to 1: where the darkening starts, as a share of the distance to the corner
        float aspectRatio = 1.0f;       ///< the output's width over its height
        Array<float, 3> padding{};
    };

    static_assert(sizeof(FxaaConstants) == 16 && sizeof(GradeConstants) == 32, "the layout of the LDR shaders' Frame rows");
    static_assert(offsetof(GradeConstants, aspectRatio) == 16, "the aspect ratio is the first float of the second row");
    static_assert(sizeof(FxaaConstants) % kConstantsAlignment == 0 && sizeof(GradeConstants) % kConstantsAlignment == 0, "a Frame block is a multiple of kConstantsAlignment");
    static_assert(std::is_standard_layout_v<FxaaConstants> && std::is_trivially_copyable_v<FxaaConstants> && std::is_standard_layout_v<GradeConstants> && std::is_trivially_copyable_v<GradeConstants>,
                  "the bytes are copied to the device");

    /// One element of the instance buffer of the instanced pipelines: what DrawConstants gives a single draw, the part of the texture the
    /// instance shows, its local lights and what the surface shaders (`Lit3DSurfaceInstanced`, `Lit3DSurfaceShadowedInstanced` and their fade
    /// forms) read besides; the others leave `params` y and z alone (but for `ShadowDepth3DCutoutInstanced` and `ShadowDepth3DFadeInstanced`,
    /// which cut by z). Its x is read by the skinned shaders (`Lit3DSkinned`, `Lit3DSkinnedShadowed`, their fade forms and
    /// `ShadowDepth3DSkinned`) as the first joint matrix, and as the size of a copy by the shaders of a fading set (`Lit3DSurfaceFadeInstanced`,
    /// `Lit3DSurfaceShadowedFadeInstanced`, `ShadowDepth3DFadeInstanced`). The defaults change nothing of the mesh and give it no local light,
    /// and are those of `Material`: a matte surface that emits nothing.
    ///
    /// An instance that bends in the wind (`pbr.w` above 0, InstanceBatches::Bend()) keeps its root in `lights` and takes no local light
    /// (`params.w` 0). Only the instanced shaders of static meshes and their depth shaders of the wind read the bend. A copy of a fading set
    /// (InstanceBatches::Fade()) keeps its root in `lights` the same way and names its size in `params.x` besides. An instance that fades by its
    /// own value (MeshInstance::fade) has a `pbr.w` below 0, EncodeInstanceFade(), which the fade shaders alone read.
    struct InstanceData {
        Mat4 model;                           ///< model to world
        Vec4 tint{1.0f, 1.0f, 1.0f, 1.0f};    ///< linear rgb and the alpha as 0 to 1
        Vec4 uvRect{0.0f, 0.0f, 1.0f, 1.0f};  ///< in UV: xy where the part of the texture starts, zw its size
        /// x: the first joint matrix of the instance in the storage block, a whole number, of a copy of a fading set its size; y: the scale of the
        /// normal map; z: the alpha below which a pixel is dropped, 0 for none; w: how many local lights `lights` names
        Vec4 params{};
        /// ObjectLights::indices; of an instance that bends, xyz: its root in the world, w: its turn of the sway, 0 to 1
        Vec4 lights{};
        /// x: metallic, y: roughness, both 0 to 1; z: the occlusion strength; w: the bend per metre, 0 for a rigid instance (WindOffset())
        Vec4 pbr{0.0f, 1.0f, 1.0f, 0.0f};
        /// xyz: linear light added to the surface, may exceed 1; w: the share of the sun that passes through it, 0 to 1, read by the surface shaders
        Vec4 emissive{};
    };

    constexpr uint32_t kInstanceModelLocation = 3;  ///< the first of four, a column of `model` each
    constexpr uint32_t kInstanceTintLocation = 7;
    constexpr uint32_t kInstanceUvRectLocation = 8;
    constexpr uint32_t kInstanceParamsLocation = 9;
    constexpr uint32_t kInstanceLightsLocation = 12;  ///< behind the locations of SkinnedVertex3D
    constexpr uint32_t kInstancePbrLocation = 13;
    constexpr uint32_t kInstanceEmissiveLocation = 14;

    /// PipelineDesc::storageStride of the skinned shaders: an element of the storage block is one column of a joint matrix, so the block is an
    /// array of Mat4 as it is. A joint matrix takes a vertex from the mesh at rest to the model in its pose, before InstanceData::model
    constexpr uint32_t kJointStorageStride = sizeof(Vec4);
    static_assert(sizeof(Mat4) == Mat4::kDimension * kJointStorageStride, "a joint matrix is its columns and nothing else");

    static_assert(std::is_standard_layout_v<InstanceData> && std::is_trivially_copyable_v<InstanceData> && sizeof(InstanceData) == 160, "InstanceData goes to the GPU as it is");

    /// The instance buffer layout of InstanceData
    [[nodiscard]] inline VertexLayout MakeInstanceDataLayout() {
        VertexLayout layout;
        layout.stride = sizeof(InstanceData);
        for (uint32_t column = 0; column < Mat4::kDimension; ++column) {
            layout.AddAttribute(kInstanceModelLocation + column, VertexFormat::Float4, static_cast<uint32_t>(offsetof(InstanceData, model) + column * sizeof(Vec4)));
        }
        layout.AddAttribute(kInstanceTintLocation, VertexFormat::Float4, offsetof(InstanceData, tint));
        layout.AddAttribute(kInstanceUvRectLocation, VertexFormat::Float4, offsetof(InstanceData, uvRect));
        layout.AddAttribute(kInstanceParamsLocation, VertexFormat::Float4, offsetof(InstanceData, params));
        layout.AddAttribute(kInstanceLightsLocation, VertexFormat::Float4, offsetof(InstanceData, lights));
        layout.AddAttribute(kInstancePbrLocation, VertexFormat::Float4, offsetof(InstanceData, pbr));
        layout.AddAttribute(kInstanceEmissiveLocation, VertexFormat::Float4, offsetof(InstanceData, emissive));
        return layout;
    }

    /// The instance buffer layout of MotionInstanceData: both matrices by columns at locations 3 to 9 and 12, the poses at 13. A skinned
    /// vertex has 10 and 11
    [[nodiscard]] inline VertexLayout MakeMotionInstanceLayout() {
        constexpr Array<uint32_t, Mat4::kDimension> kModel{3, 4, 5, 6};
        constexpr Array<uint32_t, Mat4::kDimension> kPrevious{7, 8, 9, 12};
        constexpr uint32_t kPoses = 13;
        VertexLayout layout;
        layout.stride = sizeof(MotionInstanceData);
        for (uint32_t column = 0; column < Mat4::kDimension; ++column) {
            layout.AddAttribute(kModel[column], VertexFormat::Float4, static_cast<uint32_t>(offsetof(MotionInstanceData, model) + column * sizeof(Vec4)));
            layout.AddAttribute(kPrevious[column], VertexFormat::Float4, static_cast<uint32_t>(offsetof(MotionInstanceData, previousModel) + column * sizeof(Vec4)));
        }
        layout.AddAttribute(kPoses, VertexFormat::Float4, offsetof(MotionInstanceData, poses));
        return layout;
    }

    /// ConstantsSlot::Draw of the pipelines of a fading instance set (`Lit3DSurfaceFadeInstanced`, `Lit3DSurfaceShadowedFadeInstanced`,
    /// `ShadowDepth3DFadeInstanced`), whose Frame block is that of the pass
    struct LodFadeConstants {
        Vec4 camera;   ///< xyz: the place of the camera of the picture, in the shadow pass too; w is not read
        Vec4 borders;  ///< x: LodFadeBorders::nearBorder, y: farBorder, z: endStart, w: end
    };
    static_assert(sizeof(LodFadeConstants) == 32 && sizeof(LodFadeConstants) % kConstantsAlignment == 0 && sizeof(LodFadeConstants) <= kMaxDrawConstantsBytes &&
                      std::is_standard_layout_v<LodFadeConstants> && std::is_trivially_copyable_v<LodFadeConstants>,
                  "the bytes are copied to the device");

    [[nodiscard]] inline LodFadeConstants MakeLodFadeConstants(const Vec3& camera, const LodFadeBorders& borders) {
        return {Vec4(camera, 0.0f), Vec4{borders.nearBorder, borders.farBorder, borders.endStart, borders.end}};
    }

    /// ConstantsSlot::Draw of the billboard pipelines (the shader `Particle3D`): the camera's basis, along which every quad is laid out, and how
    /// the quads of one draw are shaded. Their Frame block is LitFrameConstants up to the cascades
    struct BillboardDrawConstants {
        Vec4 cameraRight;  ///< xyz: unit, world space; w is not read
        Vec4 cameraUp;     ///< as `cameraRight`
        Vec4 lighting;     ///< x: 1 when the scene's light falls on them, else 0; y: how many local lights the picture has; z, w are not read
        Vec4 fogShares;    ///< BillboardFogShares() of the draw's blend mode
    };
    static_assert(sizeof(BillboardDrawConstants) == 64 && std::is_standard_layout_v<BillboardDrawConstants> && std::is_trivially_copyable_v<BillboardDrawConstants>,
                  "the bytes are copied to the device");

    /// What the fog does to a billboard of @p blend, so that in thick fog it is the fog's colour (`Alpha`) or changes nothing (`Add`,
    /// `Multiply`). x: how much of the fog's thickness dims its colour; y: its alpha; z: how much of the fog's colour comes in; w is 0
    [[nodiscard]] inline Vec4 BillboardFogShares(BlendMode blend) {
        switch (blend) {
            case BlendMode::Add:
                return {0.0f, 1.0f, 0.0f, 0.0f};  // the colour is scaled by the alpha as it is added
            case BlendMode::Multiply:
                return {1.0f, 1.0f, 0.0f, 0.0f};  // `src * dst + dst * (1 - a)` leaves dst only with both gone
            default:
                return {1.0f, 0.0f, 1.0f, 0.0f};
        }
    }

    /// One element of the instance buffer of the billboard pipelines: a Billboard as the shader reads it
    struct BillboardInstance {
        Vec4 placement;                       ///< xyz: the centre, world space; w: the rotation, degrees, clockwise on the screen
        Vec4 uvRect{0.0f, 0.0f, 1.0f, 1.0f};  ///< in UV: xy where the part of the texture starts, zw its size
        Vec2 size;                            ///< world units
        Color color;                          ///< sRGB, straight alpha: the shader decodes it
    };
    static_assert(sizeof(BillboardInstance) == 44 && std::is_standard_layout_v<BillboardInstance> && std::is_trivially_copyable_v<BillboardInstance>, "BillboardInstance goes to the GPU as it is");

    /// The vertices of the billboard pipelines: the corners of a quad of side 1 about its centre, x to the right and y down the screen
    [[nodiscard]] inline VertexLayout MakeBillboardCornerLayout() {
        VertexLayout layout;
        layout.stride = sizeof(Vec2);
        layout.AddAttribute(0, VertexFormat::Float2, 0);
        return layout;
    }

    /// The two triangles of the billboard pipelines' quad, over the corners of MakeBillboardCornerLayout() clockwise from the top left
    inline constexpr Array<uint16_t, 6> kBillboardIndices{0, 1, 2, 0, 2, 3};

    /// The instance buffer layout of BillboardInstance
    [[nodiscard]] inline VertexLayout MakeBillboardInstanceLayout() {
        VertexLayout layout;
        layout.stride = sizeof(BillboardInstance);
        layout.AddAttribute(1, VertexFormat::Float4, offsetof(BillboardInstance, placement));
        layout.AddAttribute(2, VertexFormat::Float4, offsetof(BillboardInstance, uvRect));
        layout.AddAttribute(3, VertexFormat::Float2, offsetof(BillboardInstance, size));
        layout.AddAttribute(4, VertexFormat::Unorm8x4, offsetof(BillboardInstance, color));
        return layout;
    }

    /// ConstantsSlot::Draw of the decal pipelines (`config/shaders/Decal3D.slang`), whose Frame block is LitFrameConstants: what rebuilds the
    /// point of a pixel from the lit pass's depth, and how the decals of one draw are blended
    struct DecalDrawConstants {
        SceneDepthConstants camera;  ///< of the depth the lit pass wrote, its texel size included
        Vec4 right;                  ///< xyz: the camera's right, unit; w: how far the lit pass drew to the right of where it would without jitter, in UV
        Vec4 up;                     ///< xyz: the camera's up, unit; w: the same downwards
        Vec4 forward;                ///< xyz: the way the camera looks, unit; w is not read
        Vec4 blending;               ///< x: 1 when the scene's light falls on them (BlendMode::Alpha), y: 1 to weigh the colour by the alpha (Multiply)
    };
    static_assert(sizeof(DecalDrawConstants) == 96 && offsetof(DecalDrawConstants, right) == 32 && offsetof(DecalDrawConstants, blending) == 80, "the layout of the decal shaders' Draw block");
    static_assert(sizeof(DecalDrawConstants) <= kMaxDrawConstantsBytes && std::is_standard_layout_v<DecalDrawConstants> && std::is_trivially_copyable_v<DecalDrawConstants>,
                  "the bytes are copied to the device");

    /// One element of the instance buffer of the decal pipelines: a Decal as the shader reads it
    struct DecalInstanceData {
        /// The rows of the matrix from the world to the box of side 1; w: the translation
        Array<Vec4, 3> toLocal{};
        Vec4 tint{1.0f, 1.0f, 1.0f, 1.0f};    ///< linear rgb and the alpha as 0 to 1
        Vec4 uvRect{0.0f, 0.0f, 1.0f, 1.0f};  ///< in UV: xy where the part of the texture starts, zw its size
        Vec4 lights{};                        ///< ObjectLights::indices
        Vec4 surface{};                       ///< x: metallic, y: roughness, z: the alpha cutoff, 0 for none, w: the scale of the normal map, 0 without one
        /// x: the cosine against the box's +Y at which the decal is gone, y: one over the way from there to where it is whole; z: the distance
        /// from the camera at which it is gone, w: one over the way to there
        Vec4 fade{};
        Vec4 extra{};  ///< x: how many local lights `lights` names
    };
    static_assert(sizeof(DecalInstanceData) == 144 && std::is_standard_layout_v<DecalInstanceData> && std::is_trivially_copyable_v<DecalInstanceData>, "DecalInstanceData goes to the GPU as it is");

    /// The vertices of the decal pipelines: the corners of a box of side 1 about its centre
    [[nodiscard]] inline VertexLayout MakeDecalBoxLayout() {
        VertexLayout layout;
        layout.stride = sizeof(Vec3);
        layout.AddAttribute(0, VertexFormat::Float3, 0);
        return layout;
    }

    /// The instance buffer layout of DecalInstanceData: its members from location 1 on, in order
    [[nodiscard]] inline VertexLayout MakeDecalInstanceLayout() {
        VertexLayout layout;
        layout.stride = sizeof(DecalInstanceData);
        for (uint32_t vector = 0; vector < sizeof(DecalInstanceData) / sizeof(Vec4); ++vector) {
            layout.AddAttribute(1 + vector, VertexFormat::Float4, static_cast<uint32_t>(vector * sizeof(Vec4)));
        }
        return layout;
    }
    static_assert(sizeof(DecalInstanceData) / sizeof(Vec4) <= kMaxVertexAttributes, "a layout has no more attributes");

    /// The local lights of one picture, at most. The shaders' copy is in `config/shaders/LocalLights.slangh`
    constexpr uint32_t kMaxLocalLights = 32;
    /// The local lights one instance takes, at most
    constexpr uint32_t kMaxLightsPerObject = 8;

    /// One local light as the lit shader reads it
    struct LocalLightData {
        Vec4 positionRange;  ///< xyz: the place, world space; w: 1 / range^2
        Vec4 colorOffset;    ///< rgb: linear colour times the intensity; w: the offset of the cone
        Vec4 axisScale;      ///< xyz: unit, the way a spot travels; w: the scale of the cone. A point light is scale 0, offset 1
    };
    static_assert(sizeof(LocalLightData) == 48 && std::is_standard_layout_v<LocalLightData> && std::is_trivially_copyable_v<LocalLightData>, "LocalLightData goes to the GPU as it is");

    /// The lights one instance takes, as its data carries them
    struct ObjectLights {
        Vec4 indices;        ///< into the picture's lights, two to a float: `low + high * kLightIndexBase`
        uint32_t count = 0;  ///< how many of them are meant
    };

    constexpr uint32_t kLightIndexBase = 256;
    constexpr uint32_t kLightIndicesPerFloat = 2;
    static_assert(kMaxLocalLights <= kLightIndexBase, "an index of a picture light fits its half of a float");
    static_assert(kMaxLightsPerObject == kLightIndicesPerFloat * 4, "the indices of an instance fill a Vec4");

    /// @p indices of picture lights, at most kMaxLightsPerObject of them
    [[nodiscard]] inline ObjectLights PackObjectLights(Span<const uint8_t> indices) {
        ASSERT(indices.size() <= kMaxLightsPerObject, "an instance takes no more lights than its data holds");
        Array<uint32_t, 4> packed{};
        for (uint32_t i = 0; i < indices.size(); ++i) {
            packed[i / kLightIndicesPerFloat] += i % kLightIndicesPerFloat == 0 ? indices[i] : indices[i] * kLightIndexBase;
        }
        return {Vec4{static_cast<float>(packed[0]), static_cast<float>(packed[1]), static_cast<float>(packed[2]), static_cast<float>(packed[3])}, static_cast<uint32_t>(indices.size())};
    }

    /// The index of light @p slot of @p packed (ObjectLights::indices)
    /// Reference of the shader for the tests, the engine does not call it
    [[nodiscard]] inline uint32_t UnpackLightIndex(const Vec4& packed, uint32_t slot) {
        const Array<float, 4> floats{packed.x, packed.y, packed.z, packed.w};
        const uint32_t pair = static_cast<uint32_t>(floats[slot / kLightIndicesPerFloat]);
        return slot % kLightIndicesPerFloat == 0 ? pair % kLightIndexBase : pair / kLightIndexBase;
    }

    /// The falloff of a local light does not grow nearer than this, so that a surface at the lamp is not infinitely bright
    constexpr float kLightMinDistance = 0.01f;

    /// The share of a local light's intensity that reaches a point: inverse square, brought to 0 at the range. The lit Slang shader must compute
    /// the same (glTF `KHR_lights_punctual`).
    [[nodiscard]] inline float LocalLightFalloff(float distanceSquared, float inverseRangeSquared) {
        const float ratio = distanceSquared * inverseRangeSquared;
        const float window = std::clamp(1.0f - ratio * ratio, 0.0f, 1.0f);
        return window * window / std::max(distanceSquared, kLightMinDistance * kLightMinDistance);
    }

    /// The share a spot gives at the angle of cosine @p cosine from its axis, with LocalLightData's scale and offset. The lit Slang shader must
    /// compute the same.
    /// Reference of the shader for the tests, the engine does not call it
    [[nodiscard]] inline float SpotFactor(float cosine, float scale, float offset) {
        const float share = std::clamp(cosine * scale + offset, 0.0f, 1.0f);
        return share * share;
    }

    /// ConstantsSlot::Frame of the instanced lit pipelines: what the pass shares, the shadow's part not read without one, the picture's local
    /// lights, the camera, behind it the environment and the fog, then the shadow's cascades, the wind and last the ambient occlusion. A surface shader may declare the front of it alone,
    /// FrameConstants or in a shadowed member ShadowedFrameConstants, and then draws without local lights; one that declares only the part before the camera
    /// (`kLitFrameBytesWithoutCamera`) draws without the camera, and one that stops after it (`kLitFrameBytesWithoutEnvironment`) without the
    /// environment and the fog. One that stops before the cascades (`kLitFrameBytesWithoutCascades`) cannot read a shadow that has them; one
    /// that stops before the wind (`kLitFrameBytesWithoutWind`) reads them, and one that stops before the ambient occlusion
    /// (`kLitFrameBytesWithoutAmbientOcclusion`) the wind too
    struct LitFrameConstants {
        ShadowedFrameConstants shadowed;
        Array<LocalLightData, kMaxLocalLights> localLights{};
        Vec4 cameraPosition{0.0f, 0.0f, 0.0f, 1.0f};  ///< xyz: world space; w: 1
        /// The nine spherical-harmonic coefficients of the environment's diffuse light (`EnvironmentIrradiance`), xyz each, already mixed for
        /// a blend. The w of the first: 0 for a single sky, else the height of level 0 of one sky of the pair texture in texels; of the second:
        /// the blend's weight, 0 to 1; the others are not read
        Array<Vec4, kShCoefficients> irradiance{};
        /// x: the environment's intensity, 0 for no environment; y: the top level of its specular texture (`EnvironmentLod`'s `topLevel`);
        /// z, w: the cosine and the sine of its yaw, by which the shader turns every direction it looks up the opposite way, so that the sky
        /// itself turns by the yaw (`RotateAboutY` with the sine negated)
        Vec4 environment{};
        Vec4 fogColor{};   ///< rgb: linear light; w: the density, 0 for no fog
        Vec4 fogParams{};  ///< x: the height falloff, y: the base height, z: the start distance; w is not read
        /// ShadowCascades::sampling, the first `shadowed.shadowParams.z` of which are meant
        Array<Vec4, kMaxShadowCascades> cascades{};
        Vec4 wind{};       ///< WindConstants::wind, all zero without wind
        Vec4 windPhase{};  ///< WindConstants::windPhase
        /// xy: one texel of the picture the lit pass draws, in UV; z: 1 when `ambientOcclusionMap` holds the frame's ambient occlusion, else 0;
        /// w is not read
        Vec4 ambientOcclusion{};
    };
    /// The size of LitFrameConstants before `cameraPosition`, which the front of the block still has
    constexpr uint32_t kLitFrameBytesWithoutCamera = static_cast<uint32_t>(offsetof(LitFrameConstants, cameraPosition));
    /// The size of LitFrameConstants before `irradiance`
    constexpr uint32_t kLitFrameBytesWithoutEnvironment = static_cast<uint32_t>(offsetof(LitFrameConstants, irradiance));
    /// The size of LitFrameConstants before `cascades`
    constexpr uint32_t kLitFrameBytesWithoutCascades = static_cast<uint32_t>(offsetof(LitFrameConstants, cascades));
    /// The size of LitFrameConstants before `wind`
    constexpr uint32_t kLitFrameBytesWithoutWind = static_cast<uint32_t>(offsetof(LitFrameConstants, wind));
    /// The size of LitFrameConstants before `ambientOcclusion`
    constexpr uint32_t kLitFrameBytesWithoutAmbientOcclusion = static_cast<uint32_t>(offsetof(LitFrameConstants, ambientOcclusion));
    static_assert(sizeof(LitFrameConstants) == 2048 && kLitFrameBytesWithoutAmbientOcclusion == 2032 && kLitFrameBytesWithoutWind == 2000 && kLitFrameBytesWithoutCascades == 1936 &&
                      kLitFrameBytesWithoutCamera == 1728 && kLitFrameBytesWithoutEnvironment == 1744 && offsetof(LitFrameConstants, localLights) == sizeof(ShadowedFrameConstants) &&
                      offsetof(LitFrameConstants, environment) == 1744 + kShCoefficients * sizeof(Vec4) &&
                      offsetof(LitFrameConstants, fogColor) == offsetof(LitFrameConstants, environment) + sizeof(Vec4) && offsetof(LitFrameConstants, fogParams) == 1920,
                  "the layout of the lit shaders' constants");
    static_assert(sizeof(LitFrameConstants) % kConstantsAlignment == 0 && sizeof(LitFrameConstants) <= kMaxFrameConstantsBytes, "a Frame block fits its slot");
    static_assert(std::is_standard_layout_v<LitFrameConstants> && std::is_trivially_copyable_v<LitFrameConstants>, "the bytes are copied to the device");

    static_assert(sizeof(ShadowPassConstants) == 64 && sizeof(ShadowedFrameConstants) == 192, "the layout of the shadow shaders' constants");
    static_assert(sizeof(ShadowPassWindConstants) == 96 && offsetof(ShadowPassWindConstants, wind) == sizeof(ShadowPassConstants) && sizeof(ShadowPassWindConstants) % kConstantsAlignment == 0 &&
                      sizeof(ShadowPassWindConstants) <= kMaxFrameConstantsBytes && std::is_trivially_copyable_v<ShadowPassWindConstants>,
                  "the depth shaders of the wind read it behind the light's matrix");
    static_assert(sizeof(ShadowPassConstants) % kConstantsAlignment == 0 && sizeof(ShadowedFrameConstants) % kConstantsAlignment == 0, "a constant block is a multiple of kConstantsAlignment");
    static_assert(sizeof(ShadowPassConstants) <= kMaxFrameConstantsBytes && sizeof(ShadowedFrameConstants) <= kMaxFrameConstantsBytes, "a Frame block fits its slot");
    static_assert(std::is_trivially_copyable_v<ShadowPassConstants> && std::is_trivially_copyable_v<ShadowedFrameConstants>, "the bytes are copied to the device");
    static_assert(sizeof(FrameConstants) == 112 && sizeof(DrawConstants) == 80, "the layout of the lit shader's constants");
    static_assert(sizeof(FrameConstants) % kConstantsAlignment == 0 && sizeof(DrawConstants) % kConstantsAlignment == 0, "a constant block is a multiple of kConstantsAlignment");
    static_assert(sizeof(FrameConstants) <= kMaxFrameConstantsBytes && sizeof(DrawConstants) <= kMaxDrawConstantsBytes, "a constant block fits its slot");
    static_assert(std::is_trivially_copyable_v<FrameConstants> && std::is_trivially_copyable_v<DrawConstants>, "the bytes are copied to the device");

    namespace Details {
        constexpr float kSrgbLinearCutoff = 0.04045f;
        constexpr float kSrgbLinearDivisor = 12.92f;
        constexpr float kSrgbOffset = 0.055f;
        constexpr float kSrgbScale = 1.055f;
        constexpr float kSrgbGamma = 2.4f;
        constexpr float kByteMax = 255.0f;
        constexpr float kClipToUv = 0.5f;  // clip space is two units wide, UV one
    }  // namespace Details

    /// An sRGB value (0 to 1) as a linear one: the exact piecewise curve of the sRGB standard
    [[nodiscard]] inline float SrgbUnitToLinear(float encoded) {
        return encoded <= Details::kSrgbLinearCutoff ? encoded / Details::kSrgbLinearDivisor : std::pow((encoded + Details::kSrgbOffset) / Details::kSrgbScale, Details::kSrgbGamma);
    }

    /// An sRGB byte (0 to 255) as a linear float (0 to 1)
    [[nodiscard]] inline float SrgbToLinear(uint8_t value) {
        return SrgbUnitToLinear(static_cast<float>(value) / Details::kByteMax);
    }

    /// The inverse of SrgbToLinear(): a linear value (0 to 1) as the nearest sRGB byte
    [[nodiscard]] inline uint8_t LinearToSrgb(float linear) {
        const float encoded = linear <= Details::kSrgbLinearCutoff / Details::kSrgbLinearDivisor ? linear * Details::kSrgbLinearDivisor
                                                                                                 : Details::kSrgbScale * std::pow(linear, 1.0f / Details::kSrgbGamma) - Details::kSrgbOffset;
        return static_cast<uint8_t>(std::clamp(encoded, 0.0f, 1.0f) * Details::kByteMax + 0.5f);
    }

    inline constexpr size_t kSrgbByteValues = 256;

    /// SrgbToLinear() of each byte, by the byte: the same floats without the power, for code that converts many colours
    [[nodiscard]] inline Array<float, kSrgbByteValues> MakeSrgbToLinearTable() {
        Array<float, kSrgbByteValues> table{};
        for (size_t value = 0; value < kSrgbByteValues; ++value) {
            table[value] = SrgbToLinear(static_cast<uint8_t>(value));
        }
        return table;
    }

    /// The linear rgb of @p color (sRGB bytes) and its alpha as 0 to 1 (alpha is not a color, it is not converted)
    [[nodiscard]] inline Vec4 ColorToLinear(const Color& color) {
        return {SrgbToLinear(color.r), SrgbToLinear(color.g), SrgbToLinear(color.b), static_cast<float>(color.a) / Details::kByteMax};
    }

    /// The share of a directional light a surface gets: `max(0, dot(normal, toLight))`, both unit and in the same space. The lit Slang shader
    /// must compute the same.
    /// Reference of the shader for the tests, the engine does not call it
    [[nodiscard]] constexpr float LambertTerm(const Vec3& normal, const Vec3& toLight) {
        return std::max(0.0f, Dot(normal, toLight));
    }

    /// Where a point of the light's clip space (after the divide by w) lies in the shadow map: u to the right, v from the top row down, since
    /// clip Y points up. The same on every backend; the shadowed lit Slang shader must compute the same.
    /// Reference of the shader for the tests, the engine does not call it
    [[nodiscard]] constexpr Vec2 ShadowMapUv(const Vec3& ndc) {
        return {Details::kClipToUv + ndc.x * Details::kClipToUv, Details::kClipToUv - ndc.y * Details::kClipToUv};
    }

}  // namespace BECore
