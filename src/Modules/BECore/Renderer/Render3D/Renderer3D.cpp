#include <BECore/GameManager/CoreManager.h>
#include <BECore/Math/Frustum.h>
#include <BECore/Renderer/Gpu/GpuBytes.h>
#include <BECore/Renderer/Gpu/PipelineRemake.h>
#include <BECore/Renderer/IRenderTarget.h>
#include <BECore/Renderer/IRenderer.h>
#include <BECore/Renderer/Material/MaterialPacking.h>
#include <BECore/Renderer/Material/MaterialResource.h>
#include <BECore/Renderer/Render3D/FullScreenPass.h>
#include <BECore/Renderer/Render3D/LitPass.h>
#include <BECore/Renderer/Render3D/PassDraws.h>
#include <BECore/Renderer/Render3D/Renderer3D.h>
#include <BECore/Renderer/Render3D/SceneDepth.h>
#include <BECore/Renderer/Render3D/ShadowCascades.h>
#include <BECore/Renderer/Shader/ShaderLibrary.h>
#include <bit>
#include <cmath>

namespace BECore {

    namespace {

        // The places of the lit variants (Renderer3D::kLitVariantCount)
        constexpr size_t kPlainVariant = 0;
        constexpr size_t kSurfaceVariant = 1;
        constexpr size_t kDoubleSidedVariant = 2;
        constexpr size_t kSkinnedVariant = 3;
        constexpr size_t kSkinnedDoubleSidedVariant = 4;
        constexpr size_t kFadeVariant = 5;
        constexpr size_t kFadeDoubleSidedVariant = 6;
        constexpr size_t kSkinnedFadeVariant = 7;
        constexpr size_t kSkinnedFadeDoubleSidedVariant = 8;
        // The kinds of shadow caster, each with a place per cull mode (Renderer3D::kShadowVariantCount)
        constexpr size_t kPlainShadowKind = 0;
        constexpr size_t kSkinnedShadowKind = 1;
        constexpr size_t kCutoutShadowKind = 2;
        constexpr size_t kWindShadowKind = 3;
        constexpr size_t kFadeShadowKind = 4;
        constexpr Array<Vec2, 4> kBillboardCorners{Vec2{-0.5f, -0.5f}, Vec2{0.5f, -0.5f}, Vec2{0.5f, 0.5f}, Vec2{-0.5f, 0.5f}};
        constexpr uint8_t kWhiteByte = 255;
        constexpr uint32_t kWhitePixelBytes = 4;

        size_t FormatIndex(ColorFormat format) {
            return static_cast<size_t>(format);
        }

        /// The way the camera looks and the right and up of its picture, unit, as Mat4::LookAt takes them
        struct CameraBasis {
            Vec3 forward;
            Vec3 right;
            Vec3 up;
        };

        CameraBasis BasisOf(const Camera3D& camera) {
            const Vec3 forward = (camera.target - camera.position).Normalized();
            const Vec3 right = Cross(forward, camera.up).Normalized();
            return {forward, right, Cross(right, forward)};
        }

        /// What the groups of the instance sets are culled, faded and boxed by, before it is known what looks
        InstanceSetDraws::View MakeSetView(const Scene3D& scene, bool shadowed, const WindConstants& wind) {
            return {.cameraPosition = scene.camera.position, .tanHalfFovY = std::tan(scene.camera.fovYRadians * 0.5f), .shadow = shadowed, .windFactor = MaxWindFactor(wind)};
        }

        SceneDepth SceneDepthOf(IGpuDepthTexture* depth, const Camera3D& camera, float aspect) {
            return {depth, camera.nearPlane, camera.farPlane, std::tan(camera.fovYRadians * 0.5f), aspect};
        }

        PipelineDesc MakeInstanced(PipelineDesc desc, ShaderId shader) {
            desc.shader = shader;
            desc.instanceLayout = MakeInstanceDataLayout();
            desc.drawConstantsSize = 0;
            desc.debugName = shader;
            return desc;
        }

        /// The instanced form of a lit pipeline, whose Frame block holds the local lights too
        PipelineDesc MakeInstancedLit(PipelineDesc desc, ShaderId shader) {
            desc = MakeInstanced(std::move(desc), shader);
            desc.frameConstantsSize = sizeof(LitFrameConstants);
            return desc;
        }

        /// Why @p environment cannot light a picture, empty when it can
        StringView EnvironmentProblem(const Environment3D& environment) {
            if (!environment.specular) {
                return "it has no texture";
            }
            if (environment.levelCount == 0 || environment.levelCount > environment.specular->GetMipLevelCount()) {
                return "its level count is 0 or more than its texture has";
            }
            if (!std::isfinite(environment.intensity) || environment.intensity < 0.0f) {
                return "its intensity is not a number of 0 or more";
            }
            if (!std::isfinite(environment.yawRadians)) {
                return "its yaw is not a number";
            }
            if (environment.blend) {
                if (!std::isfinite(environment.blend->weight)) {
                    return "its blend weight is not a number";
                }
                if (static_cast<uint32_t>(environment.specular->GetHeight()) % 2 != 0) {
                    return "its texture cannot hold a pair of skies, having an odd height";
                }
            }
            return {};
        }

        /// What the shaders read of a blend, both 0 for a single sky
        struct SkyMix {
            float skyHeight = 0.0f;  ///< level 0 of one sky of the pair texture, in texels
            float weight = 0.0f;
        };

        SkyMix SkyMixOf(const Environment3D& environment) {
            if (!environment.blend || !environment.specular) {
                return {};
            }
            return {environment.specular->GetHeight() * 0.5f, std::clamp(environment.blend->weight, 0.0f, 1.0f)};
        }

        bool IsUsableFog(const Fog3D& fog) {
            return fog.density > 0.0f && std::isfinite(fog.density) && std::isfinite(fog.heightFalloff) && std::isfinite(fog.baseHeight) && std::isfinite(fog.startDistance);
        }

        std::expected<void, String> CheckShadow(const DirectionalLight& light, const DirectionalShadow& shadow, const Camera3D& camera) {
            if (shadow.cascades == 0) {
                if (!(shadow.radius > 0.0f)) {
                    return std::unexpected(Format("Renderer3D: a shadow needs a radius above 0, not {}", shadow.radius));
                }
            } else if (!(std::isfinite(shadow.distance) && shadow.distance > camera.nearPlane)) {
                return std::unexpected(Format("Renderer3D: a shadow with cascades needs a distance above the near plane {}, not {}", camera.nearPlane, shadow.distance));
            }
            if (shadow.resolution == 0) {
                return std::unexpected(String("Renderer3D: a shadow needs a resolution above 0"));
            }
            if (!(light.direction.LengthSquared() > 0.0f)) {
                return std::unexpected(String("Renderer3D: a light without a direction casts no shadow"));
            }
            return {};
        }

        std::expected<void, String> CheckPoses(Span<const MeshInstance> instances) {
            for (const MeshInstance& instance : instances) {
                if (instance.mesh != nullptr && instance.joints.size() < instance.mesh->JointCount()) {
                    return std::unexpected(Format("Renderer3D: a skinned mesh of {} joints got {} joint matrices", instance.mesh->JointCount(), instance.joints.size()));
                }
            }
            return {};
        }

        size_t LitVariantOf(const InstanceBatch& draw) {
            const bool doubleSided = draw.cull == CullMode::None;
            if (draw.skinned && draw.fades) {
                return doubleSided ? kSkinnedFadeDoubleSidedVariant : kSkinnedFadeVariant;
            }
            if (draw.skinned) {
                return doubleSided ? kSkinnedDoubleSidedVariant : kSkinnedVariant;
            }
            if (draw.fades) {
                return doubleSided ? kFadeDoubleSidedVariant : kFadeVariant;
            }
            if (doubleSided) {
                return kDoubleSidedVariant;
            }
            return draw.surface ? kSurfaceVariant : kPlainVariant;
        }

        PipelineDesc MakeLitVariantDesc(bool shadowed, size_t variant, ColorFormat format) {
            PipelineDesc desc;
            if (variant == kPlainVariant) {
                desc = shadowed ? Renderer3D::MakeInstancedShadowedLitPipelineDesc() : Renderer3D::MakeInstancedLitPipelineDesc();
                desc.colorFormat = format;
                return desc;
            }
            if (variant == kSkinnedVariant || variant == kSkinnedDoubleSidedVariant) {
                desc = shadowed ? Renderer3D::MakeSkinnedShadowedLitPipelineDesc() : Renderer3D::MakeSkinnedLitPipelineDesc();
            } else if (variant == kSkinnedFadeVariant || variant == kSkinnedFadeDoubleSidedVariant) {
                desc = shadowed ? Renderer3D::MakeSkinnedShadowedFadeLitPipelineDesc() : Renderer3D::MakeSkinnedFadeLitPipelineDesc();
            } else if (variant == kFadeVariant || variant == kFadeDoubleSidedVariant) {
                desc = shadowed ? Renderer3D::MakeInstancedShadowedFadeLitPipelineDesc() : Renderer3D::MakeInstancedFadeLitPipelineDesc();
            } else {
                desc = shadowed ? Renderer3D::MakeInstancedSurfaceShadowedLitPipelineDesc() : Renderer3D::MakeInstancedSurfaceLitPipelineDesc();
            }
            if (variant == kDoubleSidedVariant || variant == kSkinnedDoubleSidedVariant || variant == kFadeDoubleSidedVariant || variant == kSkinnedFadeDoubleSidedVariant) {
                desc.cullMode = CullMode::None;
            }
            desc.colorFormat = format;
            return desc;
        }

        size_t ShadowKindOf(const InstanceBatch& draw) {
            if (draw.skinned) {
                return kSkinnedShadowKind;
            }
            // One depth shader for every fading caster: it cuts out and bends too
            if (draw.fades) {
                return kFadeShadowKind;
            }
            // The depth shader of the cut-out casters bends them too
            if (draw.cutout) {
                return kCutoutShadowKind;
            }
            return draw.sways ? kWindShadowKind : kPlainShadowKind;
        }

        size_t ShadowVariantOf(const InstanceBatch& draw) {
            return ShadowKindOf(draw) * EnumUtils<CullMode>::Count() + static_cast<size_t>(draw.cull);
        }

    }  // namespace

    struct Renderer3D::FramePlan {
        Span<const InstanceSet> sets;
        bool hasMeshes = false;
        bool hasSets = false;
        Optional<DirectionalShadow> shadow;  ///< none too when there is nothing to cast or take one
        uint32_t outputWidth = 0;
        uint32_t outputHeight = 0;
        float aspect = 1.0f;  ///< of the output, whatever size the picture is drawn at
        RenderSize size;

        WindConstants wind;
        CulledCounts culled;
        Span<const uint8_t> visibility;  ///< per instance; empty when every pass draws every instance
        bool choosesLights = false;
        CameraBasis camera;

        bool tonemapped = false;
        ColorFormat format = ColorFormat::Output;  ///< of the lit pass
        bool decalled = false;
        bool occluded = false;
        bool reflected = false;
        const Environment3D* skyEnvironment = nullptr;  ///< with skyPipeline
        IGpuPipeline* skyPipeline = nullptr;            ///< null: no sky
        const Environment3D* environment = nullptr;     ///< what lights the picture, null for the flat ambient
        ITexture* environmentTexture = nullptr;         ///< its texture, else the white one

        bool moves = false;   ///< the picture gets motion vectors
        bool blends = false;  ///< and is anti-aliased with the history
        Vec2 jitter;
        MotionGeometry redrawn;  ///< what the motion pass draws again

        GpuFrameInstances instances;
        GpuFrameStorage joints;
        GpuFrameInstances billboardInstances;
        GpuFrameInstances decalInstances;
    };

    PipelineDesc Renderer3D::MakeLitPipelineDesc() {
        PipelineDesc desc;
        desc.shader = ShaderIds::lit3D;
        desc.vertexLayout = MakeVertex3DLayout();
        desc.cullMode = CullMode::Back;
        desc.depthTest = true;
        desc.depthWrite = true;
        desc.depthCompare = DepthCompare::Less;
        desc.blend = BlendMode::Alpha;
        desc.depthFormat = DepthFormat::Depth32Float;
        desc.frameConstantsSize = sizeof(FrameConstants);
        desc.drawConstantsSize = sizeof(DrawConstants);
        desc.debugName = ShaderIds::lit3D;
        return desc;
    }

    PipelineDesc Renderer3D::MakeShadowedLitPipelineDesc() {
        PipelineDesc desc = MakeLitPipelineDesc();
        desc.shader = ShaderIds::lit3DShadowed;
        desc.frameConstantsSize = sizeof(ShadowedFrameConstants);
        desc.debugName = ShaderIds::lit3DShadowed;
        return desc;
    }

    PipelineDesc Renderer3D::MakeShadowDepthPipelineDesc() {
        PipelineDesc desc;
        desc.shader = ShaderIds::shadowDepth3D;
        desc.colorAttachment = false;
        desc.vertexLayout = MakeVertex3DLayout();
        desc.cullMode = CullMode::Back;
        desc.depthTest = true;
        desc.depthWrite = true;
        desc.depthCompare = DepthCompare::Less;
        desc.depthFormat = DepthFormat::Depth32Float;
        desc.frameConstantsSize = sizeof(ShadowPassConstants);
        desc.drawConstantsSize = sizeof(DrawConstants);
        desc.debugName = ShaderIds::shadowDepth3D;
        return desc;
    }

    PipelineDesc Renderer3D::MakeInstancedLitPipelineDesc() {
        return MakeInstancedLit(MakeLitPipelineDesc(), ShaderIds::lit3DInstanced);
    }

    PipelineDesc Renderer3D::MakeInstancedShadowedLitPipelineDesc() {
        return MakeInstancedLit(MakeShadowedLitPipelineDesc(), ShaderIds::lit3DShadowedInstanced);
    }

    PipelineDesc Renderer3D::MakeInstancedShadowDepthPipelineDesc() {
        return MakeInstanced(MakeShadowDepthPipelineDesc(), ShaderIds::shadowDepth3DInstanced);
    }

    PipelineDesc Renderer3D::MakeInstancedCutoutShadowDepthPipelineDesc() {
        PipelineDesc desc = MakeInstanced(MakeShadowDepthPipelineDesc(), ShaderIds::shadowDepth3DCutoutInstanced);
        desc.frameConstantsSize = sizeof(ShadowPassWindConstants);
        return desc;
    }

    PipelineDesc Renderer3D::MakeInstancedWindShadowDepthPipelineDesc() {
        PipelineDesc desc = MakeInstanced(MakeShadowDepthPipelineDesc(), ShaderIds::shadowDepth3DWindInstanced);
        desc.frameConstantsSize = sizeof(ShadowPassWindConstants);
        return desc;
    }

    PipelineDesc Renderer3D::MakeInstancedSurfaceLitPipelineDesc() {
        return MakeInstancedLit(MakeLitPipelineDesc(), ShaderIds::lit3DSurfaceInstanced);
    }

    PipelineDesc Renderer3D::MakeInstancedSurfaceShadowedLitPipelineDesc() {
        return MakeInstancedLit(MakeShadowedLitPipelineDesc(), ShaderIds::lit3DSurfaceShadowedInstanced);
    }

    PipelineDesc Renderer3D::MakeInstancedFadeLitPipelineDesc() {
        PipelineDesc desc = MakeInstancedLit(MakeLitPipelineDesc(), ShaderIds::lit3DSurfaceFadeInstanced);
        desc.drawConstantsSize = sizeof(LodFadeConstants);
        return desc;
    }

    PipelineDesc Renderer3D::MakeInstancedShadowedFadeLitPipelineDesc() {
        PipelineDesc desc = MakeInstancedLit(MakeShadowedLitPipelineDesc(), ShaderIds::lit3DSurfaceShadowedFadeInstanced);
        desc.drawConstantsSize = sizeof(LodFadeConstants);
        return desc;
    }

    PipelineDesc Renderer3D::MakeInstancedFadeShadowDepthPipelineDesc() {
        PipelineDesc desc = MakeInstanced(MakeShadowDepthPipelineDesc(), ShaderIds::shadowDepth3DFadeInstanced);
        desc.frameConstantsSize = sizeof(ShadowPassWindConstants);
        desc.drawConstantsSize = sizeof(LodFadeConstants);
        return desc;
    }

    PipelineDesc Renderer3D::MakeSkinnedLitPipelineDesc() {
        PipelineDesc desc = MakeInstancedLit(MakeLitPipelineDesc(), ShaderIds::lit3DSkinned);
        desc.vertexLayout = MakeSkinnedVertex3DLayout();
        desc.storageStride = kJointStorageStride;
        return desc;
    }

    PipelineDesc Renderer3D::MakeSkinnedFadeLitPipelineDesc() {
        PipelineDesc desc = MakeSkinnedLitPipelineDesc();
        desc.shader = ShaderIds::lit3DSkinnedFade;
        desc.debugName = desc.shader;
        return desc;
    }

    PipelineDesc Renderer3D::MakeSkinnedShadowedFadeLitPipelineDesc() {
        PipelineDesc desc = MakeSkinnedShadowedLitPipelineDesc();
        desc.shader = ShaderIds::lit3DSkinnedShadowedFade;
        desc.debugName = desc.shader;
        return desc;
    }

    PipelineDesc Renderer3D::MakeSkinnedShadowedLitPipelineDesc() {
        PipelineDesc desc = MakeInstancedLit(MakeShadowedLitPipelineDesc(), ShaderIds::lit3DSkinnedShadowed);
        desc.vertexLayout = MakeSkinnedVertex3DLayout();
        desc.storageStride = kJointStorageStride;
        return desc;
    }

    PipelineDesc Renderer3D::MakeSkinnedShadowDepthPipelineDesc() {
        PipelineDesc desc = MakeInstanced(MakeShadowDepthPipelineDesc(), ShaderIds::shadowDepth3DSkinned);
        desc.vertexLayout = MakeSkinnedVertex3DLayout();
        desc.storageStride = kJointStorageStride;
        return desc;
    }

    PipelineDesc Renderer3D::MakeSkyPipelineDesc(ColorFormat format) {
        PipelineDesc desc = MakeFullScreenPipelineDesc(ShaderIds::sky, sizeof(SkyConstants), format, BlendMode::Alpha);
        // The lit pass has a depth attachment, and a pipeline is bound only in a pass that agrees with its formats; the sky neither tests nor
        // writes it (the defaults)
        desc.depthFormat = DepthFormat::Depth32Float;
        return desc;
    }

    PipelineDesc Renderer3D::MakeBillboardPipelineDesc(BlendMode blend, ColorFormat format) {
        PipelineDesc desc;
        desc.shader = ShaderIds::particle3D;
        desc.vertexLayout = MakeBillboardCornerLayout();
        desc.instanceLayout = MakeBillboardInstanceLayout();
        desc.cullMode = CullMode::None;
        // Hidden by what is nearer, and hiding nothing: the billboards behind one show through it
        desc.depthTest = true;
        desc.depthWrite = false;
        desc.depthCompare = DepthCompare::Less;
        desc.blend = blend;
        desc.colorFormat = format;
        desc.depthFormat = DepthFormat::Depth32Float;
        desc.frameConstantsSize = kLitFrameBytesWithoutCascades;
        desc.drawConstantsSize = sizeof(BillboardDrawConstants);
        desc.debugName = ShaderIds::particle3D;
        return desc;
    }

    Mat4 Renderer3D::LightViewProjection(const DirectionalLight& light, const DirectionalShadow& shadow) {
        const Vec3 direction = light.direction.Normalized();
        const float radius = shadow.radius;
        const Mat4 view = Mat4::LookAt(shadow.center - direction * radius, shadow.center, ShadowLightUp(direction));
        return Mat4::Orthographic(-radius, radius, -radius, radius, 0.0f, 2.0f * radius) * view;
    }

    Mat4 Renderer3D::ViewProjection(const Camera3D& camera, float aspect) {
        return camera.ProjectionMatrix(aspect) * camera.ViewMatrix();
    }

    FrameConstants Renderer3D::MakeFrameConstants(const Scene3D& scene, float aspect) {
        FrameConstants constants;
        constants.viewProjection = ViewProjection(scene.camera, aspect);
        constants.lightDirection = Vec4(-scene.light.direction.Normalized(), 0.0f);
        const Vec4 light = ColorToLinear(scene.light.color);
        constants.lightColor = Vec4(light.XYZ() * scene.light.intensity, 1.0f);
        const Vec4 ambient = ColorToLinear(scene.ambient.color);
        constants.ambientColor = Vec4(ambient.XYZ() * scene.ambient.intensity, 1.0f);
        return constants;
    }

    SkyConstants Renderer3D::MakeSkyConstants(const Scene3D& scene, float aspect, const Vec2& jitter) {
        const Camera3D& camera = scene.camera;
        const auto [forward, right, up] = BasisOf(camera);
        const float halfHeight = std::tan(camera.fovYRadians * 0.5f);
        SkyConstants constants;
        constants.right = Vec4(right * (halfHeight * aspect), 0.0f);
        constants.up = Vec4(up * halfHeight, 0.0f);
        // The pixel that is drawn the jitter further looks where the one that much before it did (clip y is up, v down)
        constants.forward = Vec4(forward - right * (2.0f * jitter.x * halfHeight * aspect) + up * (2.0f * jitter.y * halfHeight), 0.0f);
        if (const Optional<Environment3D>& environment = scene.environment) {
            constants.sky = Vec4(environment->skyIntensity, std::cos(environment->yawRadians), std::sin(environment->yawRadians), 0.0f);
            const SkyMix mix = SkyMixOf(*environment);
            constants.right.w = mix.skyHeight;
            constants.up.w = mix.weight;
        }
        return constants;
    }

    void Renderer3D::FillEnvironmentConstants(const Environment3D* environment, const Fog3D& fog, LitFrameConstants& frame) {
        frame.irradiance = {};
        frame.environment = {};
        if (environment != nullptr) {
            const SkyMix mix = SkyMixOf(*environment);
            for (size_t i = 0; i < kShCoefficients; ++i) {
                const Vec3 coefficient = environment->blend ? Lerp(environment->irradiance[i], environment->blend->irradiance[i], mix.weight) : environment->irradiance[i];
                frame.irradiance[i] = Vec4(coefficient, 0.0f);
            }
            frame.irradiance[0].w = mix.skyHeight;
            frame.irradiance[1].w = mix.weight;
            frame.environment = Vec4(environment->intensity, static_cast<float>(environment->levelCount - 1), std::cos(environment->yawRadians), std::sin(environment->yawRadians));
        }
        frame.fogColor = Vec4(ColorToLinear(fog.color).XYZ(), 0.0f);
        frame.fogParams = {};
        if (IsUsableFog(fog)) {
            frame.fogColor.w = fog.density;
            frame.fogParams = Vec4(fog.heightFalloff, fog.baseHeight, std::max(fog.startDistance, 0.0f), 0.0f);
        }
    }

    DrawConstants Renderer3D::MakeDrawConstants(const MeshInstance& instance) {
        return DrawConstants{instance.model, ColorToLinear(instance.material.tint)};
    }

    void Renderer3D::Reset() {
        _white = {};
        _shadowMap = {};
        _depth = {};
        _previousDepth = {};
        _shadowDepthPipelines = {};
        _skyPipelines = {};
        _billboardPipelines = {};
        _billboardCorners = {};
        _billboardIndices = {};
        _decalPass.Reset();
        _reflections.Reset();
        _litPipelines = {};
        _materialPipelines.Clear();
        _post.Reset();
        _motion.Reset();
        _temporal.Drop();
        _blurredMovement = false;
        _upscale.Reset();
        _ambientOcclusion.Reset();
        _steps = {};
        _occluderDraws.clear();
        _occluderSetDraws.clear();
        _litBindings.clear();
        _setBindings.clear();
        _device = {};
    }

    void Renderer3D::MeasureBounds(const Scene3D& scene) {
        BE_PROFILE_SCOPE("Renderer3D::MeasureBounds");
        const size_t count = scene.instances.size();
        const size_t blocks = (count + AabbBlock::kLanes - 1) / AabbBlock::kLanes;
        const size_t chunks = (blocks + kCullChunkBlocks - 1) / kCullChunkBlocks;
        _bounds.resize(blocks);
        _boxed.assign(blocks, 0);
        _chunkBounds.resize(chunks);
        constexpr float kNan = std::numeric_limits<float>::quiet_NaN();
        constexpr CenterExtents kNoBox{{kNan, kNan, kNan}, {}};
        constexpr float kInfinity = std::numeric_limits<float>::infinity();
        // The box of the last static mesh seen, as center and half size: a run of instances of one mesh looks it up once. A skinned mesh's box
        // depends on the instance's joints, so it never takes part
        const Mesh* runMesh = nullptr;
        Optional<CenterExtents> runBox;
        for (size_t chunk = 0; chunk < chunks; ++chunk) {
            const size_t end = std::min(count, (chunk + 1) * kCullChunkInstances);
            // Aabb::Extend() keeps what it had when a coordinate is a NaN, so a box with one stays out of the union without a test
            Aabb around{{kInfinity, kInfinity, kInfinity}, {-kInfinity, -kInfinity, -kInfinity}};
            for (size_t i = chunk * kCullChunkInstances; i < end; ++i) {
                const MeshInstance& instance = scene.instances[i];
                const size_t block = i / AabbBlock::kLanes;
                const size_t lane = i % AabbBlock::kLanes;
                Optional<CenterExtents> local;
                if (instance.mesh == nullptr) {
                    // No mesh, no box, whatever `bounds` says (LocalBounds())
                } else if (instance.bounds) {
                    local = CenterExtentsOf(*instance.bounds);
                } else if (instance.mesh == runMesh) {
                    local = runBox;
                } else {
                    const Optional<Aabb> box = instance.mesh->GetBounds(instance.joints);
                    if (box) {
                        local = CenterExtentsOf(*box);
                    }
                    if (instance.mesh->JointCount() == 0) {
                        runMesh = instance.mesh;
                        runBox = local;
                    }
                }
                if (local) {
                    const CenterExtents world = TransformCenterExtents(instance.model, *local);
                    _bounds[block].Set(lane, world);
                    _boxed[block] |= static_cast<uint8_t>(1u << lane);
                    around.Extend(Aabb{world.center - world.half, world.center + world.half});
                } else {
                    _bounds[block].Set(lane, kNoBox);
                }
            }
            // A box still inverted on an axis took no box with a number on it
            const bool measured = around.min.x <= around.max.x && around.min.y <= around.max.y && around.min.z <= around.max.z;
            _chunkBounds[chunk] = measured ? Optional<Aabb>(around) : std::nullopt;
        }
    }

    Optional<Aabb> Renderer3D::MeasuredBounds(size_t index) const {
        const size_t block = index / AabbBlock::kLanes;
        const size_t lane = index % AabbBlock::kLanes;
        if ((_boxed[block] & (1u << lane)) == 0) {
            return std::nullopt;
        }
        return _bounds[block].Get(lane);
    }

    ShadowCascades Renderer3D::FitCascades(const Scene3D& scene, float aspect, const InstanceSetDraws::View& setView) {
        _casterBounds.clear();
        for (size_t i = 0; i < scene.instances.size(); ++i) {
            // An instance without a mesh casts nothing; the fit would take it for a caster whose place is unknown
            if (scene.instances[i].mesh != nullptr) {
                _casterBounds.push_back(MeasuredBounds(i));
            }
        }
        InstanceSetDraws::AppendCasterBounds({scene.instanceSets.data(), scene.instanceSets.size()}, setView, _casterBounds);
        return FitShadowCascades(scene.camera, aspect, scene.light.direction, *scene.light.shadow, {_casterBounds.data(), _casterBounds.size()});
    }

    uint32_t Renderer3D::LightFrustums(const Scene3D& scene, Array<Frustum, kMaxShadowCascades>& frustums) const {
        const Optional<DirectionalShadow>& shadow = scene.light.shadow;
        if (!shadow) {
            return 0;
        }
        if (_cascades.count == 0) {
            frustums[0] = Frustum::FromViewProjection(LightViewProjection(scene.light, *shadow));
            return 1;
        }
        for (uint32_t i = 0; i < _cascades.count; ++i) {
            frustums[i] = Frustum::FromViewProjection(_cascades.viewProjections[i]);
        }
        return _cascades.count;
    }

    Renderer3D::CulledCounts Renderer3D::Cull(const Scene3D& scene, float aspect) {
        BE_PROFILE_SCOPE("Renderer3D::Cull");
        const Mat4 viewProjection = ViewProjection(scene.camera, aspect);
        const Frustum camera = Frustum::FromViewProjection(viewProjection);
        // What the shadow map looks through: a box, or one per cascade
        Array<Frustum, kMaxShadowCascades> light{};
        const uint32_t lightCount = LightFrustums(scene, light);
        // A light's box that holds the whole view reaches whatever the view reaches, so what is in the picture needs no test against it. Each
        // cascade is around a part of the view and answers for none of the rest
        const bool lightHoldsView = lightCount > 0 && _cascades.count == 0 && light[0].Contains(viewProjection);
        CulledCounts culled;
        const size_t count = scene.instances.size();
        _visibility.resize(count);
        // A chunk whose boxes a frustum holds whole needs no test of its blocks. Every plane keeps an instance without a box and one with a NaN,
        // so only the boxes in the union matter
        const auto chunkIsKept = [&](size_t chunk) {
            const Optional<Aabb>& around = _chunkBounds[chunk];
            if (!around) {
                return true;
            }
            if (!camera.Contains(*around)) {
                return false;
            }
            bool shadowKeeps = lightCount == 0 || lightHoldsView;
            for (uint32_t i = 0; i < lightCount && !shadowKeeps; ++i) {
                shadowKeeps = light[i].Contains(*around);
            }
            return shadowKeeps;
        };
        constexpr uint8_t kInBoth = kDrawnInPicture | kDrawnInShadowMap;
        for (size_t chunk = 0; chunk < _chunkBounds.size(); ++chunk) {
            const size_t firstInstance = chunk * kCullChunkInstances;
            if (chunkIsKept(chunk)) {
                std::fill(_visibility.begin() + firstInstance, _visibility.begin() + std::min(count, firstInstance + kCullChunkInstances), kInBoth);
                continue;
            }
            const size_t endBlock = std::min(_bounds.size(), (chunk + 1) * kCullChunkBlocks);
            for (size_t block = chunk * kCullChunkBlocks; block < endBlock; ++block) {
                const size_t first = block * AabbBlock::kLanes;
                const size_t lanes = std::min(count - first, AabbBlock::kLanes);
                const uint32_t listed = (1u << lanes) - 1u;  // the last block has lanes past the end of the list
                const uint32_t picture = camera.IntersectsEach(_bounds[block]) & listed;
                // Without a shadow one set serves, so that the two passes' instances are written once
                uint32_t shadowMap = lightCount == 0 || lightHoldsView ? picture : 0;
                for (uint32_t i = 0; i < lightCount && shadowMap != listed; ++i) {
                    shadowMap |= light[i].IntersectsEach(_bounds[block]) & listed;
                }
                for (size_t lane = 0; lane < lanes; ++lane) {
                    _visibility[first + lane] = static_cast<uint8_t>(((picture >> lane) & 1u) * kDrawnInPicture | ((shadowMap >> lane) & 1u) * kDrawnInShadowMap);
                }
                culled.picture += static_cast<uint32_t>(lanes) - static_cast<uint32_t>(std::popcount(picture));
                culled.shadowMap += lightCount == 0 ? 0 : static_cast<uint32_t>(lanes) - static_cast<uint32_t>(std::popcount(shadowMap));
            }
        }
        return culled;
    }

    bool Renderer3D::ApplyFades(Span<const MeshInstance> instances, bool filled, bool shadowed) {
        constexpr uint8_t kInBoth = kDrawnInPicture | kDrawnInShadowMap;
        bool taken = false;
        for (size_t i = 0; i < instances.size(); ++i) {
            const uint8_t passes = InstanceBatches::PassesOf(instances[i], shadowed);
            if (passes == kInBoth) {
                continue;
            }
            if (!filled) {
                _visibility.assign(instances.size(), kInBoth);
                filled = true;
            }
            _visibility[i] &= passes;
            taken = true;
        }
        return taken;
    }

    void Renderer3D::ChooseLights(const Scene3D& scene, float aspect) {
        _lightSelection.ChoosePicture({scene.localLights.data(), scene.localLights.size()}, Frustum::FromViewProjection(ViewProjection(scene.camera, aspect)), scene.camera.position);
        if (_lightSelection.PictureLights().empty()) {
            return;
        }
        _objectLights.resize(scene.instances.size());
        for (size_t i = 0; i < scene.instances.size(); ++i) {
            const MeshInstance& instance = scene.instances[i];
            if (instance.mesh == nullptr || (_cullingEnabled && (_visibility[i] & kDrawnInPicture) == 0)) {
                _objectLights[i] = {};
                continue;
            }
            const Optional<Aabb> bounds = _cullingEnabled ? MeasuredBounds(i) : WorldBounds(instance);
            _objectLights[i] = bounds ? _lightSelection.ChooseForBox(*bounds) : _lightSelection.ChooseAt(instance.model.TransformPoint({}));
        }
    }

    std::expected<Renderer3D::RenderSize, String> Renderer3D::Prepare(IRenderer& renderer, IGpuDevice& device, uint32_t width, uint32_t height, float scale) {
        if (_device.Get() != &device) {
            Reset();
            _device = IntrusivePtr<IGpuDevice>(&device);
        }
        RenderSize size{width, height};
        if (PrepareUpscale(renderer, device, width, height, scale)) {
            size = {_upscale.ColorTarget().GetWidth(), _upscale.ColorTarget().GetHeight(), true};
        }
        if (!_depth || _depth->GetWidth() != size.width || _depth->GetHeight() != size.height) {
            _depth = device.CreateDepthTexture(size.width, size.height);
            if (!_depth) {
                return std::unexpected(Format("Renderer3D: no depth texture of {} x {}", size.width, size.height));
            }
        }
        if (!_white) {
            const Array<uint8_t, kWhitePixelBytes> pixel = {kWhiteByte, kWhiteByte, kWhiteByte, kWhiteByte};
            _white = renderer.CreateTexture(pixel.data(), 1, 1);
            if (!_white) {
                return std::unexpected(String("Renderer3D: no white texture"));
            }
        }
        return size;
    }

    bool Renderer3D::PreparePreviousDepth(IGpuDevice& device, const RenderSize& size, bool wanted) {
        const auto prepare = [&]() -> std::expected<void, String> {
            if (!_previousDepth || _previousDepth->GetWidth() != size.width || _previousDepth->GetHeight() != size.height) {
                _previousDepth = device.CreateDepthTexture(size.width, size.height);
            }
            if (!_previousDepth) {
                return std::unexpected(Format("no depth texture of {} x {}", size.width, size.height));
            }
            return {};
        };
        return _steps.previousDepth.Prepare(wanted, prepare, [this] { _previousDepth = {}; }, "Renderer3D: the temporal anti-aliasing is not drawn");
    }

    bool Renderer3D::PrepareUpscale(IRenderer& renderer, IGpuDevice& device, uint32_t width, uint32_t height, float scale) {
        const auto prepare = [&] { return _upscale.Prepare(renderer, device, width, height, scale).transform_error([scale](const String& why) { return Format("scale {}: {}", scale, why); }); };
        return _steps.upscale.Prepare(UpscalePass::IsScaled(scale), prepare, [this] { _upscale.Release(); }, "Renderer3D: the render scale is not applied, the picture is drawn at the whole size");
    }

    const Environment3D* Renderer3D::FindWellFormedEnvironment(const Scene3D& scene) {
        if (!scene.environment) {
            _steps.environmentFailureReported = false;
            return nullptr;
        }
        const StringView problem = EnvironmentProblem(*scene.environment);
        if (problem.empty()) {
            _steps.environmentFailureReported = false;
            return &*scene.environment;
        }
        if (!_steps.environmentFailureReported) {
            _steps.environmentFailureReported = true;
            LOG_WARNING("Renderer3D: the scene's environment is not used, the flat ambient light is and there is no sky: {}", problem);
        }
        return nullptr;
    }

    const Environment3D* Renderer3D::FindUsableEnvironment(const Scene3D& scene) {
        const Environment3D* const environment = FindWellFormedEnvironment(scene);
        // An intensity of 0 gives no light, which the shader reads as no environment: the flat ambient is the light then
        return environment != nullptr && environment->intensity > 0.0f ? environment : nullptr;
    }

    const Environment3D* Renderer3D::FindSkyEnvironment(const Scene3D& scene) {
        const Environment3D* const environment = FindWellFormedEnvironment(scene);
        return environment != nullptr && environment->showSky && environment->skyIntensity > 0.0f && std::isfinite(environment->skyIntensity) ? environment : nullptr;
    }

    IGpuPipeline* Renderer3D::PrepareSky(IGpuDevice& device, ColorFormat format, bool wanted) {
        IntrusivePtr<IGpuPipeline>& pipeline = _skyPipelines[FormatIndex(format)];
        const auto prepare = [&] { return MakePipelineOnce(device, MakeSkyPipelineDesc(format), pipeline, "Renderer3D"); };
        return _steps.sky.Prepare(wanted, prepare, [] {}, "Renderer3D: the sky is not drawn, the background is the clear colour") ? pipeline.Get() : nullptr;
    }

    bool Renderer3D::PrepareTonemap(IRenderer& renderer, IGpuDevice& device, uint32_t width, uint32_t height, const PostSettings& settings) {
        const auto prepare = [&] {
            return _post.Prepare(renderer, device, width, height, settings).transform_error([&settings](const String& why) {
                return Format("{}: {}", EnumUtils<Tonemap>::ToString(settings.tonemap), why);
            });
        };
        return _steps.tonemap.Prepare(settings.tonemap != Tonemap::None, prepare, [this] { _post.ReleaseTargets(); }, "Renderer3D: the tonemap is not drawn, the picture is not tonemapped");
    }

    bool Renderer3D::PrepareMotion(IRenderer& renderer, IGpuDevice& device, const RenderSize& size, const Scene3D& scene, float aspect, Span<const uint8_t> visibility, bool wanted,
                                   MotionGeometry& geometry) {
        if (!wanted) {
            _steps.motionPartFailureReported = false;
        }
        const auto prepare = [&] { return _motion.Prepare(renderer, device, size.width, size.height); };
        const auto release = [this] {
            _motion.Release();
            _temporal.Drop();
        };
        if (!_steps.motion.Prepare(wanted, prepare, release, "Renderer3D: the motion vectors are not drawn")) {
            return false;
        }
        const Optional<uint64_t>& key = scene.temporal.frame;
        const TemporalMoment moment{key ? *key : ++_renderCount, !key, scene.temporal.cut, size.width, size.height, scene.temporal.seconds};
        _temporalKey = moment.frame;
        _temporalStep = _temporal.Advance(moment, CameraView{scene.camera, aspect}, geometry.wind);
        _motionHistory.Begin(_temporalStep);
        geometry.previousWind = _temporal.PreviousWind();
        _motionBatches.Build({scene.instances.data(), scene.instances.size()}, visibility, _motionHistory);
        const std::expected<void, String> objects = _motion.PrepareObjects(device, _motionBatches, geometry);
        if (!objects && !_steps.motionPartFailureReported) {
            _steps.motionPartFailureReported = true;
            LOG_WARNING("Renderer3D: a part of the motion vectors is not drawn: {}", objects.error());
        }
        return true;
    }

    void Renderer3D::FollowShaderReplacements(IGpuDevice& device) {
        const ShaderLibrary& library = CoreManager::GetShaderLibrary();
        const uint64_t revision = library.GetRevision();
        if (revision == _shaderRevision) {
            return;
        }
        for (Array<Array<IntrusivePtr<IGpuPipeline>, kLitVariantCount>, 2>& byFormat : _litPipelines) {
            for (Array<IntrusivePtr<IGpuPipeline>, kLitVariantCount>& pipelines : byFormat) {
                RemakeIfShaderReplaced(device, library, _shaderRevision, pipelines);
            }
        }
        RemakeIfShaderReplaced(device, library, _shaderRevision, _shadowDepthPipelines);
        RemakeIfShaderReplaced(device, library, _shaderRevision, _skyPipelines);
        for (Array<IntrusivePtr<IGpuPipeline>, kBlendModeCount>& byFormat : _billboardPipelines) {
            RemakeIfShaderReplaced(device, library, _shaderRevision, byFormat);
        }
        _materialPipelines.FollowShaderReplacements(device, _shaderRevision);
        _decalPass.FollowShaderReplacements(device, library, _shaderRevision);
        _reflections.FollowShaderReplacements(device, library, _shaderRevision);
        _post.FollowShaderReplacements(device, library, _shaderRevision);
        _motion.FollowShaderReplacements(device, library, _shaderRevision);
        _upscale.FollowShaderReplacements(device, library, _shaderRevision);
        _ambientOcclusion.FollowShaderReplacements(device, library, _shaderRevision);
        _shaderRevision = revision;
    }

    std::expected<void, String> Renderer3D::PrepareBillboards(IGpuDevice& device, ColorFormat format) {
        if (_billboards.Draws().empty()) {
            return {};
        }
        for (const BillboardDraw& draw : _billboards.Draws()) {
            IntrusivePtr<IGpuPipeline>& pipeline = _billboardPipelines[FormatIndex(format)][static_cast<size_t>(draw.blend)];
            if (std::expected<void, String> made = MakePipelineOnce(device, MakeBillboardPipelineDesc(draw.blend, format), pipeline, "Renderer3D"); !made) {
                return made;
            }
        }
        if (!_billboardCorners) {
            const Span<const std::byte> bytes = ByteSpanOf(kBillboardCorners);
            _billboardCorners = device.CreateBuffer({BufferUsage::Vertex, static_cast<uint32_t>(bytes.size()), ShaderIds::particle3D}, bytes);
        }
        if (!_billboardIndices) {
            const Span<const std::byte> bytes = ByteSpanOf(kBillboardIndices);
            _billboardIndices = device.CreateBuffer({BufferUsage::Index, static_cast<uint32_t>(bytes.size()), ShaderIds::particle3D}, bytes);
        }
        if (!_billboardCorners || !_billboardIndices) {
            return std::unexpected(String("Renderer3D: no buffer for the quad of the billboards"));
        }
        return {};
    }

    bool Renderer3D::PrepareDecals(IGpuDevice& device, bool wanted, bool shadowed, ColorFormat format) {
        const auto prepare = [&] { return _decalPass.Prepare(device, _decals.Draws(), shadowed, format); };
        return _steps.decals.Prepare(wanted, prepare, [] {}, "Renderer3D: the decals are not drawn");
    }

    bool Renderer3D::PrepareReflections(IRenderer& renderer, IGpuDevice& device, const RenderSize& size, float maxRoughness, bool wanted) {
        const bool selected = wanted && _reflections.Select(_batches.LitDraws(), _batches.Instances(), _batches.TranslucentBegin(), maxRoughness);
        const auto prepare = [&] { return _reflections.Prepare(renderer, device, size.width, size.height); };
        return _steps.reflections.Prepare(selected, prepare, [this] { _reflections.Release(); }, "Renderer3D: the screen-space reflections are not drawn");
    }

    std::expected<void, String> Renderer3D::PrepareShadowPipeline(IGpuDevice& device, const InstanceBatch& draw) {
        IntrusivePtr<IGpuPipeline>& pipeline = _shadowDepthPipelines[ShadowVariantOf(draw)];
        if (pipeline) {
            return {};
        }
        PipelineDesc desc;
        if (draw.skinned) {
            desc = MakeSkinnedShadowDepthPipelineDesc();
        } else if (draw.fades) {
            desc = MakeInstancedFadeShadowDepthPipelineDesc();
        } else if (draw.cutout) {
            desc = MakeInstancedCutoutShadowDepthPipelineDesc();
        } else {
            desc = draw.sways ? MakeInstancedWindShadowDepthPipelineDesc() : MakeInstancedShadowDepthPipelineDesc();
        }
        desc.cullMode = draw.cull;
        return MakePipelineOnce(device, desc, pipeline, "Renderer3D");
    }

    std::expected<LitBinding, String> Renderer3D::PrepareLitBinding(IGpuDevice& device, const InstanceBatch& draw, bool shadowed, ColorFormat format) {
        const size_t variant = LitVariantOf(draw);
        LitBinding binding;
        if (const MaterialResource* const material = draw.material) {
            if (!material->GetShader().Empty()) {
                binding = _materialPipelines.FindOwnShader(device, *material, draw.skinned, shadowed, _cascades.count > 0, draw.cull, format);
            }
            if (binding.pipeline == nullptr) {
                binding.pipeline = _materialPipelines.FindSurface(device, *material, MakeLitVariantDesc(shadowed, variant, format), variant, shadowed, draw.cull);
            }
        }
        if (binding.pipeline == nullptr) {
            IntrusivePtr<IGpuPipeline>& pipeline = _litPipelines[FormatIndex(format)][shadowed ? 1 : 0][variant];
            if (!pipeline) {
                if (std::expected<void, String> made = MakePipelineOnce(device, MakeLitVariantDesc(shadowed, variant, format), pipeline, "Renderer3D"); !made) {
                    return std::unexpected(std::move(made.error()));
                }
            }
            binding.pipeline = pipeline.Get();
        }
        return binding;
    }

    std::expected<void, String> Renderer3D::PreparePipelines(IGpuDevice& device, Span<const InstanceSet> sets, bool shadowed, ColorFormat format) {
        const Span<const InstanceBatch> setBindings = _setDraws.Bindings();
        if (shadowed) {
            for (const InstanceBatch& draw : _batches.ShadowDraws()) {
                if (std::expected<void, String> made = PrepareShadowPipeline(device, draw); !made) {
                    return made;
                }
            }
            for (const InstanceSetDraw& draw : _setDraws.ShadowDraws()) {
                if (std::expected<void, String> made = PrepareShadowPipeline(device, setBindings[draw.set]); !made) {
                    return made;
                }
            }
        }
        _litBindings.clear();
        for (const InstanceBatch& draw : _batches.LitDraws()) {
            std::expected<LitBinding, String> binding = PrepareLitBinding(device, draw, shadowed, format);
            if (!binding) {
                return std::unexpected(std::move(binding.error()));
            }
            _litBindings.push_back(*binding);
        }
        _setBindings.clear();
        _setBindings.resize(sets.size());
        for (const InstanceSetDraw& draw : _setDraws.LitDraws()) {
            // The groups of one set are next to each other
            if (_setBindings[draw.set].pipeline != nullptr) {
                continue;
            }
            std::expected<LitBinding, String> binding = PrepareLitBinding(device, setBindings[draw.set], shadowed, format);
            if (!binding) {
                return std::unexpected(std::move(binding.error()));
            }
            _setBindings[draw.set] = *binding;
        }
        return {};
    }

    std::expected<void, String> Renderer3D::PrepareShadowMap(IGpuDevice& device, uint32_t resolution) {
        const uint32_t width = resolution * ShadowAtlasColumns(_cascades.count);
        const uint32_t height = resolution * ShadowAtlasRows(_cascades.count);
        if (!_shadowMap || _shadowMap->GetWidth() != width || _shadowMap->GetHeight() != height) {
            _shadowMap = device.CreateDepthTexture(width, height);
            if (!_shadowMap) {
                return std::unexpected(Format("Renderer3D: no shadow map of {} x {}", width, height));
            }
        }
        return {};
    }

    void Renderer3D::DrawDepth(IGpuDevice& device, const GpuFrameInstances& instances, const GpuFrameStorage& joints, Span<const InstanceSet> sets, const Vec3& cameraPosition,
                               const ShadowPassWindConstants& frame, Span<const InstanceBatch> draws, Span<const InstanceSetDraw> setDraws, FrameCosts* costs) {
        // A pipeline without the wind reads the matrix at the front alone
        PassPipeline pipeline(device, ByteSpanOf(frame));
        const auto bind = [this, &device, &pipeline](const InstanceBatch& draw) {
            pipeline.Use(*_shadowDepthPipelines[ShadowVariantOf(draw)]);
            // The depth shader of the fading casters samples whatever the caster is: a solid one has white, and no cutoff to fall below
            if (draw.cutout || draw.fades) {
                if (draw.cutout && draw.texture != nullptr) {
                    device.SetTexture(kLitTextureSlot, *draw.texture, TextureSampling{.wrap = draw.wraps.baseColor});
                } else {
                    device.SetTexture(kLitTextureSlot, *_white);
                }
            }
        };
        DrawBatches(device, instances, joints, draws, bind, kDrawUncut, kWholeBatch, costs, FrameCostPass::Shadow);
        const auto bindSet = [this, &device, &bind, &cameraPosition](const InstanceSetDraw& draw) {
            const InstanceBatch& binding = _setDraws.Bindings()[draw.set];
            bind(binding);
            if (binding.fades) {
                SetFadeConstants(device, cameraPosition, draw.fade);
            }
        };
        DrawSetGroups(device, sets, setDraws, bindSet, kEveryGroup, costs, FrameCostPass::Shadow);
    }

    void Renderer3D::DrawShadowMap(IGpuDevice& device, const GpuFrameInstances& instances, const GpuFrameStorage& joints, Span<const InstanceSet> sets, const Vec3& cameraPosition,
                                   const Mat4& lightViewProjection, const WindConstants& wind, uint32_t resolution, FrameCosts* costs) {
        PassDesc pass;
        pass.colorAttachment = false;
        pass.depth = PassDepth{_shadowMap.Get(), PassLoadOp::Clear, 1.0f};
        pass.debugName = ShaderIds::shadowDepth3D;
        device.BeginPass(pass);
        const auto drawCasters = [&](const Mat4& viewProjection) {
            DrawDepth(device, instances, joints, sets, cameraPosition, {viewProjection, wind.wind, wind.windPhase}, _batches.ShadowDraws(), _setDraws.ShadowDraws(), costs);
        };
        if (_cascades.count == 0) {
            drawCasters(lightViewProjection);
        }
        const uint32_t columns = ShadowAtlasColumns(_cascades.count);
        const float side = static_cast<float>(resolution);
        for (uint32_t i = 0; i < _cascades.count; ++i) {
            const Rect tile{static_cast<float>(i % columns) * side, static_cast<float>(i / columns) * side, side, side};
            device.SetViewport(tile);
            // A device may rasterize past its viewport, into the neighbour
            device.SetScissor(tile);
            drawCasters(_cascades.viewProjections[i]);
        }
        device.EndPass();
    }

    bool Renderer3D::PrepareAmbientOcclusion(IRenderer& renderer, IGpuDevice& device, Span<const InstanceSet> sets, const RenderSize& size, const AmbientOcclusionSettings& settings) {
        const auto prepare = [&] {
            // The pipelines first: one the device refuses then costs no textures made and let go of at every frame
            std::expected<void, String> prepared = PrepareOccluders(device, sets);
            if (prepared) {
                prepared = _ambientOcclusion.Prepare(renderer, device, size.width, size.height, settings);
            }
            return prepared;
        };
        return _steps.ambientOcclusion.Prepare(
            AmbientOcclusionStrengthOf(settings) > 0.0f, prepare, [this] { _ambientOcclusion.Release(); }, "Renderer3D: the ambient occlusion is not drawn, the picture has none");
    }

    std::expected<void, String> Renderer3D::PrepareOccluders(IGpuDevice& device, Span<const InstanceSet> sets) {
        _occluderDraws.clear();
        const uint32_t translucentBegin = _batches.TranslucentBegin();
        for (const InstanceBatch& draw : _batches.LitDraws()) {
            const InstanceRange opaque = OpaquePart(draw, translucentBegin);
            // The share of an instance that fades is dropped by the lit shaders alone: a depth shader would draw it whole
            if (draw.fades || opaque.Empty()) {
                continue;
            }
            InstanceBatch occluder = draw;
            occluder.instanceCount = opaque.end - opaque.first;
            if (std::expected<void, String> made = PrepareShadowPipeline(device, occluder); !made) {
                return made;
            }
            _occluderDraws.push_back(occluder);
        }
        _occluderSetDraws.clear();
        for (const InstanceSetDraw& draw : _setDraws.LitDraws()) {
            if (!InstanceBatches::IsOpaque(sets[draw.set].material)) {
                continue;
            }
            if (std::expected<void, String> made = PrepareShadowPipeline(device, _setDraws.Bindings()[draw.set]); !made) {
                return made;
            }
            _occluderSetDraws.push_back(draw);
        }
        return {};
    }

    void Renderer3D::DrawAmbientOcclusion(IGpuDevice& device, const GpuFrameInstances& instances, const GpuFrameStorage& joints, Span<const InstanceSet> sets, const Camera3D& camera, float aspect,
                                          const WindConstants& wind, const Vec2& jitter) {
        PassDesc pass;
        pass.colorAttachment = false;
        pass.depth = PassDepth{&_ambientOcclusion.Depth(), PassLoadOp::Clear, 1.0f};
        pass.debugName = ShaderIds::ambientOcclusion;
        device.BeginPass(pass);
        // The lit pass reads the occlusion at its own pixel, so the occluders are drawn jittered as it is
        DrawDepth(device, instances, joints, sets, camera.position, {JitteredProjection(ViewProjection(camera, aspect), jitter), wind.wind, wind.windPhase},
                  {_occluderDraws.data(), _occluderDraws.size()}, {_occluderSetDraws.data(), _occluderSetDraws.size()}, nullptr);
        device.EndPass();
        _ambientOcclusion.Record(device, SceneDepthOf(&_ambientOcclusion.Depth(), camera, aspect));
    }

    void Renderer3D::CullFrame(const Scene3D& scene, FramePlan& plan) {
        // The fit of the cascades and the culling both take the boxes of the instances
        const bool cascaded = plan.shadow && plan.shadow->cascades > 0;
        if (_cullingEnabled || cascaded) {
            MeasureBounds(scene);
        }
        plan.wind = MakeWindConstants(scene.wind);
        _cascades = cascaded ? FitCascades(scene, plan.aspect, MakeSetView(scene, plan.shadow.has_value(), plan.wind)) : ShadowCascades{};
        const bool culls = _cullingEnabled && plan.hasMeshes;
        if (culls) {
            plan.culled = Cull(scene, plan.aspect);
        }
        const bool faded = ApplyFades({scene.instances.data(), scene.instances.size()}, culls, plan.shadow.has_value());
        // Else every instance has both bits (with no light the shadow-map bit copies the picture bit, see Cull), the case the build has a shorter path for
        if (faded || plan.culled.picture != 0 || plan.culled.shadowMap != 0) {
            plan.visibility = {_visibility.data(), _visibility.size()};
        }
    }

    void Renderer3D::BatchFrame(const Scene3D& scene, FramePlan& plan) {
        const bool hasLitBillboards = std::any_of(scene.billboardGroups.begin(), scene.billboardGroups.end(), [](const BillboardGroup& group) { return group.lit && !group.billboards.empty(); });
        // A decal with nothing to lie on is not looked at
        const Span<const Decal> decals = plan.hasMeshes || plan.hasSets ? Span<const Decal>{scene.decals.data(), scene.decals.size()} : Span<const Decal>{};
        plan.choosesLights = (plan.hasMeshes || hasLitBillboards || !decals.empty()) && !scene.localLights.empty();
        _objectLights.clear();
        if (plan.choosesLights) {
            ChooseLights(scene, plan.aspect);
        }
        Optional<Frustum> decalView;
        if (_cullingEnabled && !decals.empty()) {
            decalView = Frustum::FromViewProjection(ViewProjection(scene.camera, plan.aspect));
        }
        _decals.Build(decals, decalView, scene.camera.position, plan.choosesLights ? &_lightSelection : nullptr);
        // Only a picture with a decal in view draws what takes none apart
        _batches.Build({scene.instances.data(), scene.instances.size()}, plan.visibility, {_objectLights.data(), _objectLights.size()}, !_decals.Draws().empty());
        InstanceSetDraws::View setView = MakeSetView(scene, plan.shadow.has_value(), plan.wind);
        Array<Frustum, kMaxShadowCascades> lightFrustums{};
        if (_cullingEnabled && plan.hasSets) {
            setView.camera = Frustum::FromViewProjection(ViewProjection(scene.camera, plan.aspect));
            setView.light = {lightFrustums.data(), LightFrustums(scene, lightFrustums)};
        }
        _setDraws.Build(plan.sets, setView);
        plan.camera = BasisOf(scene.camera);
        _billboards.Build({scene.billboardGroups.data(), scene.billboardGroups.size()}, scene.camera.position, plan.camera.forward);
    }

    std::expected<void, String> Renderer3D::PrepareFrame(IRenderer& renderer, IGpuDevice& device, const Scene3D& scene, FramePlan& plan) {
        plan.tonemapped = PrepareTonemap(renderer, device, plan.size.width, plan.size.height, scene.post);
        plan.format = plan.tonemapped ? ColorFormat::Rgba16Float : ColorFormat::Output;
        if (std::expected<void, String> made = PreparePipelines(device, plan.sets, plan.shadow.has_value(), plan.format); !made) {
            return made;
        }
        if (std::expected<void, String> made = PrepareBillboards(device, plan.format); !made) {
            return made;
        }
        const uint32_t translucentBegin = _batches.TranslucentBegin();
        const auto setTakesDecals = [&plan](const InstanceSetDraw& draw) { return TakesDecals(plan.sets[draw.set]); };
        const auto batchTakesDecals = [translucentBegin](const InstanceBatch& draw) { return TakesDecals(draw, translucentBegin); };
        const bool decalsSeen = !_decals.Draws().empty() && (std::any_of(_setDraws.LitDraws().begin(), _setDraws.LitDraws().end(), setTakesDecals) ||
                                                             std::any_of(_batches.LitDraws().begin(), _batches.LitDraws().end(), batchTakesDecals));
        plan.decalled = PrepareDecals(device, decalsSeen, plan.shadow.has_value(), plan.format);
        // Without a mesh or a set there is nothing that occludes or is occluded
        plan.occluded = PrepareAmbientOcclusion(renderer, device, plan.sets, plan.size, plan.hasMeshes || plan.hasSets ? scene.ambientOcclusion : AmbientOcclusionSettings{});
        // They read the lit picture from the chain's float target, and a view in the picture's place shows none
        const bool reflects = plan.tonemapped && _post.View() == PostView::Picture && IsScreenReflectionOn(scene.screenReflections);
        plan.reflected = PrepareReflections(renderer, device, plan.size, scene.screenReflections.maxRoughness, reflects);
        plan.skyEnvironment = FindSkyEnvironment(scene);
        plan.skyPipeline = PrepareSky(device, plan.format, plan.skyEnvironment != nullptr);
        plan.environment = FindUsableEnvironment(scene);
        plan.environmentTexture = plan.environment != nullptr ? plan.environment->specular.Get() : _white.Get();
        if (plan.shadow) {
            return PrepareShadowMap(device, plan.shadow->resolution);
        }
        return {};
    }

    void Renderer3D::PrepareMoment(IRenderer& renderer, IGpuDevice& device, const Scene3D& scene, FramePlan& plan) {
        // A view replaces the anti-aliasing with the rest of the chain, which then makes none of it
        const bool antiAliases = PreparePreviousDepth(device, plan.size, plan.tonemapped && _post.TemporalActive());
        // The blur asks for the motion alone: no jitter and no previous depth
        const bool blurAsked = plan.tonemapped && _post.MotionBlurActive();
        const bool wantsMotion = plan.tonemapped && (_post.View() == PostView::Motion || antiAliases || blurAsked);
        // What the motion pass draws again of the lit pass; its blocks of the frame are filled in once they are added
        plan.redrawn = {.sets = plan.sets,
                        .setDraws = _setDraws.LitDraws(),
                        .setBindings = _setDraws.Bindings(),
                        .wind = plan.wind,
                        .litDraws = _batches.LitDraws(),
                        .translucentBegin = _batches.TranslucentBegin(),
                        .billboards = _billboards.Draws(),
                        .billboardCorners = _billboardCorners.Get(),
                        .billboardIndices = _billboardIndices.Get(),
                        .cameraRight = plan.camera.right,
                        .cameraUp = plan.camera.up,
                        .white = _white.Get()};
        plan.moves = PrepareMotion(renderer, device, plan.size, scene, plan.aspect, plan.visibility, wantsMotion, plan.redrawn);
        // Without motion vectors there is nothing to follow the history by, and a camera that jitters with nothing to blend it away would shake
        plan.blends = antiAliases && plan.moves;
        const bool changed = plan.moves && (!SameView(_temporal.Current(), _temporal.Previous()) || !_motionBatches.Draws().empty());
        _blurredMovement = blurAsked && changed;
        if (!plan.blends) {
            _post.DropTemporal();
            return;
        }
        const Vec2 offset = JitterOfKey(_temporalKey);
        plan.jitter = Vec2{offset.x / static_cast<float>(plan.size.width), offset.y / static_cast<float>(plan.size.height)};
        if (_post.AdvanceTemporal(_temporalStep, plan.jitter, changed)) {
            std::swap(_depth, _previousDepth);
        }
    }

    void Renderer3D::CountFrame(IRenderer& renderer, const FramePlan& plan) const {
        renderer.CountCulled(plan.culled.picture + _setDraws.CulledInstances(), plan.culled.shadowMap + _setDraws.CulledShadowInstances());
        renderer.CountGrouped(_setDraws.DrawnInstances());
        if (plan.choosesLights) {
            renderer.CountLights(static_cast<uint32_t>(_lightSelection.PictureLights().size()), _lightSelection.DroppedLights(), _lightSelection.LimitedObjects());
        }
    }

    void Renderer3D::UploadFrame(IGpuDevice& device, FramePlan& plan) {
        BE_PROFILE_SCOPE("Renderer3D::Upload");
        // An empty block is an error: with everything culled there is none, and the passes still open, so that the color load op is carried out
        if (const Span<const InstanceData> data = _batches.Instances(); !data.empty()) {
            plan.instances = device.AddFrameInstances(AsByteSpan(data), sizeof(InstanceData));
        }
        if (const Span<const Mat4> poses = _batches.Joints(); !poses.empty()) {
            plan.joints = device.AddFrameStorage(AsByteSpan(poses), kJointStorageStride);
        }
        if (const Span<const BillboardInstance> data = _billboards.Instances(); !data.empty()) {
            plan.billboardInstances = device.AddFrameInstances(AsByteSpan(data), sizeof(BillboardInstance));
        }
        if (plan.decalled) {
            plan.decalInstances = device.AddFrameInstances(AsByteSpan(_decals.Instances()), sizeof(DecalInstanceData));
            plan.decalled = !plan.decalInstances.Empty();
        }
        plan.redrawn.instances = plan.instances;
        plan.redrawn.joints = plan.joints;
        plan.redrawn.billboardInstances = plan.billboardInstances;
    }

    LitFrameConstants Renderer3D::MakeLitFrame(const Scene3D& scene, const FramePlan& plan) const {
        LitFrameConstants frame;
        if (plan.choosesLights) {
            const Span<const LocalLightData> lights = _lightSelection.PictureLights();
            std::copy(lights.begin(), lights.end(), frame.localLights.begin());
        }
        ShadowedFrameConstants& shadowed = frame.shadowed;
        shadowed.lit = MakeFrameConstants(scene, plan.aspect);
        shadowed.lit.viewProjection = JitteredProjection(shadowed.lit.viewProjection, plan.jitter);
        frame.cameraPosition = Vec4(scene.camera.position, 1.0f);
        frame.wind = plan.wind.wind;
        frame.windPhase = plan.wind.windPhase;
        frame.ambientOcclusion = Vec4{1.0f / static_cast<float>(plan.size.width), 1.0f / static_cast<float>(plan.size.height), plan.occluded ? 1.0f : 0.0f, 0.0f};
        FillEnvironmentConstants(plan.environment, scene.fog, frame);
        if (plan.shadow) {
            const float texel = 1.0f / static_cast<float>(plan.shadow->resolution);
            if (plan.shadow->cascades > 0) {
                shadowed.lightViewProjection = _cascades.base;
                shadowed.shadowParams = Vec4(texel, 0.0f, static_cast<float>(_cascades.count), 0.0f);
                frame.cascades = _cascades.sampling;
            } else {
                shadowed.lightViewProjection = LightViewProjection(scene.light, *plan.shadow);
                shadowed.shadowParams = Vec4(texel, plan.shadow->bias / (2.0f * plan.shadow->radius), 0.0f, 0.0f);
            }
        }
        return frame;
    }

    void Renderer3D::DrawPicture(IGpuDevice& device, const Scene3D& scene, const FramePlan& plan, const PassDesc& pass, const LitFrameConstants& frame, FrameCosts* costs) {
        const auto setIsSeeThrough = [&plan](const InstanceSetDraw& draw) { return !InstanceBatches::IsOpaque(plan.sets[draw.set].material); };
        // Reflections lie on the opaque picture, so with them what is see-through is drawn over them in a pass of its own
        const bool seeThroughLater =
            plan.reflected && (!_batches.TranslucentInstances().empty() || !plan.billboardInstances.Empty() || std::any_of(_setDraws.LitDraws().begin(), _setDraws.LitDraws().end(), setIsSeeThrough));
        LitPass lit(LitPassInput{.device = device,
                                 .pass = pass,
                                 .frame = frame,
                                 .split = {.decalled = plan.decalled, .seeThroughLater = seeThroughLater, .translucentBegin = _batches.TranslucentBegin()},
                                 .sets = plan.sets,
                                 .setDraws = _setDraws,
                                 .setBindings = {_setBindings.data(), _setBindings.size()},
                                 .batches = _batches,
                                 .batchBindings = {_litBindings.data(), _litBindings.size()},
                                 .instances = plan.instances,
                                 .joints = plan.joints,
                                 .billboards = _billboards,
                                 .billboardInstances = plan.billboardInstances,
                                 .billboardPipelines = _billboardPipelines[FormatIndex(plan.format)],
                                 .billboardCorners = _billboardCorners.Get(),
                                 .billboardIndices = _billboardIndices.Get(),
                                 .pictureLights = plan.choosesLights ? static_cast<float>(_lightSelection.PictureLights().size()) : 0.0f,
                                 .white = *_white,
                                 .environment = *plan.environmentTexture,
                                 .shadowMap = plan.shadow ? _shadowMap.Get() : nullptr,
                                 .occlusion = plan.occluded ? &_ambientOcclusion.Result() : nullptr,
                                 .anisotropy = _anisotropy,
                                 .cameraPosition = scene.camera.position,
                                 .cameraRight = plan.camera.right,
                                 .cameraUp = plan.camera.up,
                                 .skyPipeline = plan.skyPipeline,
                                 .skyTexture = plan.skyPipeline != nullptr ? plan.skyEnvironment->specular.Get() : nullptr,
                                 .sky = plan.skyPipeline != nullptr ? MakeSkyConstants(scene, plan.aspect, plan.jitter) : SkyConstants{},
                                 .width = plan.size.width,
                                 .height = plan.size.height,
                                 .costs = costs});
        const auto depthOf = [this, &scene, &plan](uint32_t listIndex) {
            const MeshInstance& instance = scene.instances[listIndex];
            const Optional<Aabb> box = _cullingEnabled ? MeasuredBounds(listIndex) : WorldBounds(instance);
            const Vec3 center = box ? CenterExtentsOf(*box).center : instance.model.TransformPoint({});
            return Dot(center - scene.camera.position, plan.camera.forward);
        };
        lit.Begin();
        if (plan.decalled) {
            lit.Draw(LitPhase::UnderDecals, depthOf);
            device.EndPass();
            RecordDecals(device, scene, plan, pass, frame, costs);
            lit.Continue();
        }
        lit.Draw(LitPhase::Main, depthOf);
        device.EndPass();
        if (plan.reflected) {
            RecordReflections(device, scene, plan, pass, frame);
        }
        if (seeThroughLater) {
            lit.Continue();
            lit.Draw(LitPhase::SeeThrough, depthOf);
            device.EndPass();
        }
    }

    void Renderer3D::RecordDecals(IGpuDevice& device, const Scene3D& scene, const FramePlan& plan, const PassDesc& pass, const LitFrameConstants& frame, FrameCosts* costs) {
        DecalPassInput input;
        input.pass = pass;
        input.depth = _depth.Get();
        input.shadowMap = plan.shadow ? _shadowMap.Get() : nullptr;
        input.occlusion = plan.occluded ? &_ambientOcclusion.Result() : nullptr;
        input.environment = plan.environmentTexture;
        input.white = _white.Get();
        input.frame = &frame;
        input.constants.camera = MakeSceneDepthConstants(SceneDepthOf(_depth.Get(), scene.camera, plan.aspect), plan.size.width, plan.size.height);
        input.constants.right = Vec4(plan.camera.right, plan.jitter.x);
        input.constants.up = Vec4(plan.camera.up, plan.jitter.y);
        input.constants.forward = Vec4(plan.camera.forward, 0.0f);
        input.anisotropy = _anisotropy;
        input.format = plan.format;
        _decalPass.Record(device, input, _decals.Draws(), plan.decalInstances);
        if (costs != nullptr) {
            for (const DecalDraw& draw : _decals.Draws()) {
                costs->CountOther(FrameCostPass::Main, uint64_t{DecalPass::kBoxTriangles} * draw.instanceCount);
            }
        }
    }

    void Renderer3D::RecordReflections(IGpuDevice& device, const Scene3D& scene, const FramePlan& plan, const PassDesc& pass, const LitFrameConstants& frame) {
        ScreenReflectionInput input;
        input.color = pass.target;
        input.depth = _depth.Get();
        input.occlusion = plan.occluded ? &_ambientOcclusion.Result() : nullptr;
        input.environment = plan.environmentTexture;
        input.white = _white.Get();
        input.frame = &frame;
        input.settings = scene.screenReflections;
        input.nearPlane = scene.camera.nearPlane;
        input.farPlane = scene.camera.farPlane;
        input.tanHalfFovY = std::tan(scene.camera.fovYRadians * 0.5f);
        input.anisotropy = _anisotropy;
        _reflections.Record(device, input, plan.instances);
    }

    void Renderer3D::ResolvePicture(IGpuDevice& device, const Scene3D& scene, const FramePlan& plan, const PassDesc& output) {
        const SceneDepth depth = SceneDepthOf(_depth.Get(), scene.camera, plan.aspect);
        if (plan.moves) {
            _motion.Record(device, depth, _temporal.Current(), _temporal.Previous(), _motionBatches, plan.redrawn, plan.jitter);
        }
        TemporalInput history;
        if (plan.blends) {
            const Camera3D& previous = _temporal.Previous().camera;
            history = {_previousDepth.Get(), PreviousFromView(_temporal.Current(), _temporal.Previous()), previous.nearPlane, previous.farPlane};
        }
        _post.Resolve(device, output, &depth, plan.moves ? &_motion.Target() : nullptr, plan.blends ? &history : nullptr, _temporal.Interval());
    }

    std::expected<void, String> Renderer3D::Render(IRenderer& renderer, const Scene3D& scene, const PassDesc& base) {
        // A request is for this call alone, whatever comes of it
        const IntrusivePtr<FrameCosts> costs = std::move(_frameCosts);
        // Only a picture that gets as far as its moment says whether it holds a streak
        _blurredMovement = false;
        FramePlan plan;
        plan.sets = {scene.instanceSets.data(), scene.instanceSets.size()};
        plan.hasMeshes = std::any_of(scene.instances.begin(), scene.instances.end(), [](const MeshInstance& instance) { return instance.mesh != nullptr; });
        plan.hasSets = std::any_of(plan.sets.begin(), plan.sets.end(), InstanceSetDraws::IsDrawable);
        const bool hasBillboards = std::any_of(scene.billboardGroups.begin(), scene.billboardGroups.end(), [](const BillboardGroup& group) { return !group.billboards.empty(); });
        if (!plan.hasMeshes && !plan.hasSets && !hasBillboards) {
            _temporal.Drop();
            _post.DropTemporal();
            if (costs) {
                costs->Finish();
            }
            return {};
        }
        // Without a mesh or a set nothing casts a shadow or takes one
        plan.shadow = plan.hasMeshes || plan.hasSets ? scene.light.shadow : Optional<DirectionalShadow>{};
        if (plan.shadow) {
            if (std::expected<void, String> checked = CheckShadow(scene.light, *plan.shadow, scene.camera); !checked) {
                return checked;
            }
        }
        if (std::expected<void, String> checked = CheckPoses({scene.instances.data(), scene.instances.size()}); !checked) {
            return checked;
        }
        std::expected<IGpuDevice*, String> device = RequireGpuDevice(renderer);
        if (!device) {
            return std::unexpected(device.error());
        }

        const float width = base.target ? static_cast<float>(base.target->GetWidth()) : renderer.GetOutputWidth();
        const float height = base.target ? static_cast<float>(base.target->GetHeight()) : renderer.GetOutputHeight();
        if (width < 1.0f || height < 1.0f) {
            return std::unexpected(String("Renderer3D: the target has no size"));
        }
        IGpuDevice& gpu = **device;
        plan.outputWidth = static_cast<uint32_t>(width);
        plan.outputHeight = static_cast<uint32_t>(height);
        // The size the picture is drawn at counts pixels alone: every aspect stays that of the output
        plan.aspect = width / height;
        const std::expected<RenderSize, String> size = Prepare(renderer, gpu, plan.outputWidth, plan.outputHeight, scene.renderScale);
        if (!size) {
            return std::unexpected(size.error());
        }
        plan.size = *size;
        FollowShaderReplacements(gpu);
        _anisotropy = ClampAnisotropy(scene.anisotropy, gpu.GetMaxAnisotropy());

        CullFrame(scene, plan);
        BatchFrame(scene, plan);
        // Everything is made before anything is recorded, so that a failure records nothing
        if (std::expected<void, String> made = PrepareFrame(renderer, gpu, scene, plan); !made) {
            return made;
        }
        PrepareMoment(renderer, gpu, scene, plan);

        CountFrame(renderer, plan);
        UploadFrame(gpu, plan);
        if (costs) {
            costs->ReadBatches(_batches, plan.visibility);
        }
        const LitFrameConstants frame = MakeLitFrame(scene, plan);
        if (plan.shadow) {
            DrawShadowMap(gpu, plan.instances, plan.joints, plan.sets, scene.camera.position, frame.shadowed.lightViewProjection, plan.wind, plan.shadow->resolution, costs.Get());
        }
        if (plan.occluded) {
            DrawAmbientOcclusion(gpu, plan.instances, plan.joints, plan.sets, scene.camera, plan.aspect, plan.wind, plan.jitter);
        }

        // Where the finished picture goes: the caller's target, or that of the upscale, which is stretched over it at the end
        PassDesc output = base;
        if (plan.size.scaled) {
            output.target = &_upscale.ColorTarget();
        }
        PassDesc pass = output;
        if (plan.tonemapped) {
            pass.target = &_post.ColorTarget();
        }
        if (plan.tonemapped || plan.size.scaled) {
            // A target of the renderer's own starts as the output would have: with the caller's clear colour, else with what the frame starts with
            pass.colorLoadOp = PassLoadOp::Clear;
            pass.clearColor = base.colorLoadOp == PassLoadOp::Clear ? base.clearColor : renderer.GetOutputClearColor();
        }
        pass.depth = PassDepth{_depth.Get(), PassLoadOp::Clear, 1.0f};
        DrawPicture(gpu, scene, plan, pass, frame, costs.Get());

        if (plan.tonemapped) {
            ResolvePicture(gpu, scene, plan, output);
        }
        if (plan.size.scaled) {
            _upscale.Record(gpu, base, plan.outputWidth, plan.outputHeight);
        }
        if (costs) {
            costs->Finish();
        }
        return {};
    }

}  // namespace BECore
