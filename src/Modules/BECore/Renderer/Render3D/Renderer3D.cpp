#include <BECore/GameManager/CoreManager.h>
#include <BECore/Math/Frustum.h>
#include <BECore/Renderer/Gpu/PipelineRemake.h>
#include <BECore/Renderer/IRenderTarget.h>
#include <BECore/Renderer/IRenderer.h>
#include <BECore/Renderer/Material/MaterialPacking.h>
#include <BECore/Renderer/Material/MaterialResource.h>
#include <BECore/Renderer/Render3D/EnvironmentBinding.h>
#include <BECore/Renderer/Render3D/FullScreenPass.h>
#include <BECore/Renderer/Render3D/Renderer3D.h>
#include <BECore/Renderer/Render3D/SceneDepth.h>
#include <BECore/Renderer/Render3D/ShadowCascades.h>
#include <BECore/Renderer/Shader/ShaderLibrary.h>
#include <bit>
#include <cmath>

namespace BECore {

    namespace {

        constexpr uint32_t kLitTextureSlot = 0;
        constexpr uint32_t kShadowTextureSlot = 1;
        // The slots of a surface shader's maps, in the order of `Lit3D.slang`: the normal map, then the metallic-roughness, occlusion and
        // emissive maps; the shadow map, when there is one, takes the slot before them
        constexpr uint32_t kFirstMapSlot = 1;
        constexpr uint32_t kShadowedFirstMapSlot = 2;
        constexpr uint32_t kSurfaceMapCount = 4;
        // The environment's slot is the last numbered one of every instanced lit shader: the first map slot of the plain one, behind the maps of a
        // surface one. The screen texture, the ambient occlusion, is the slot behind it
        constexpr uint32_t kSurfaceEnvironmentOffset = kSurfaceMapCount;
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
        // The places of the shadow variants (Renderer3D::kShadowVariantCount)
        constexpr size_t kPlainShadowVariant = 0;
        constexpr size_t kDoubleSidedShadowVariant = 1;
        constexpr size_t kSkinnedShadowVariant = 2;
        constexpr size_t kSkinnedDoubleSidedShadowVariant = 3;
        constexpr size_t kCutoutShadowVariant = 4;
        constexpr size_t kCutoutDoubleSidedShadowVariant = 5;
        constexpr size_t kWindShadowVariant = 6;
        constexpr size_t kWindDoubleSidedShadowVariant = 7;
        constexpr size_t kFadeShadowVariant = 8;
        constexpr size_t kFadeDoubleSidedShadowVariant = 9;
        constexpr Array<Vec2, 4> kBillboardCorners{Vec2{-0.5f, -0.5f}, Vec2{0.5f, -0.5f}, Vec2{0.5f, 0.5f}, Vec2{-0.5f, 0.5f}};
        constexpr uint8_t kWhiteByte = 255;
        constexpr uint32_t kWhitePixelBytes = 4;

        size_t FormatIndex(ColorFormat format) {
            return static_cast<size_t>(format);
        }

        template <typename T>
        Span<const std::byte> BytesOf(const T& value) {
            return {reinterpret_cast<const std::byte*>(&value), sizeof(T)};
        }

        template <typename T>
        Span<const std::byte> BytesOfAll(Span<const T> values) {
            return {reinterpret_cast<const std::byte*>(values.data()), values.size() * sizeof(T)};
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

        std::expected<void, String> MakePipeline(IGpuDevice& device, const PipelineDesc& desc, IntrusivePtr<IGpuPipeline>& pipeline) {
            std::expected<IntrusivePtr<IGpuPipeline>, String> made = device.CreatePipeline(desc);
            if (!made) {
                return std::unexpected(Format("Renderer3D: the pipeline {} was refused: {}", desc.shader.ToStringView(), made.error()));
            }
            pipeline = std::move(*made);
            return {};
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
            if (draw.skinned && draw.fades) {
                return draw.doubleSided ? kSkinnedFadeDoubleSidedVariant : kSkinnedFadeVariant;
            }
            if (draw.skinned) {
                return draw.doubleSided ? kSkinnedDoubleSidedVariant : kSkinnedVariant;
            }
            if (draw.fades) {
                return draw.doubleSided ? kFadeDoubleSidedVariant : kFadeVariant;
            }
            if (draw.doubleSided) {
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

        size_t ShadowVariantOf(const InstanceBatch& draw) {
            if (draw.skinned) {
                return draw.doubleSided ? kSkinnedDoubleSidedShadowVariant : kSkinnedShadowVariant;
            }
            // One depth shader for every fading caster: it cuts out and bends too
            if (draw.fades) {
                return draw.doubleSided ? kFadeDoubleSidedShadowVariant : kFadeShadowVariant;
            }
            // The depth shader of the cut-out casters bends them too
            if (draw.cutout) {
                return draw.doubleSided ? kCutoutDoubleSidedShadowVariant : kCutoutShadowVariant;
            }
            if (draw.sways) {
                return draw.doubleSided ? kWindDoubleSidedShadowVariant : kWindShadowVariant;
            }
            return draw.doubleSided ? kDoubleSidedShadowVariant : kPlainShadowVariant;
        }

        /// Sets the pipeline of the draws of a pass, and with it the Frame block, which a change of pipeline drops
        class PassPipeline {
        public:
            PassPipeline(IGpuDevice& device, Span<const std::byte> frameConstants) : _device(device), _frameConstants(frameConstants) {}

            void Use(IGpuPipeline& pipeline) {
                if (_bound == &pipeline) {
                    return;
                }
                _device.SetPipeline(pipeline);
                // A pipeline reads the front of the block: without shadows or local lights a shorter one
                _device.SetConstants(ConstantsSlot::Frame, _frameConstants.first(pipeline.GetDesc().frameConstantsSize));
                _bound = &pipeline;
            }

            /// For the next pass, in which nothing is bound yet
            void Restart() {
                _bound = nullptr;
            }

        private:
            IGpuDevice& _device;
            Span<const std::byte> _frameConstants;
            const IGpuPipeline* _bound = nullptr;
        };

        /// The @p cut of DrawBatches() for a pass that draws nothing between its instances
        constexpr auto kDrawUncut = [](const InstanceBatch&, const auto&) {};

        /// The instances from `first` up to `end` of those a pass draws from
        struct InstanceRange {
            uint32_t first = 0;
            uint32_t end = 0;
        };

        /// The @p part of DrawBatches() for a pass that draws all of each batch
        constexpr auto kWholeBatch = [](const InstanceBatch& draw) { return InstanceRange{draw.firstInstance, draw.firstInstance + draw.instanceCount}; };
        /// The @p takes of DrawSetGroups() for a pass that draws every group
        constexpr auto kEveryGroup = [](const InstanceSetDraw&) { return true; };

        /// One instanced draw per batch of @p draws over @p instances and, for the skinned ones, @p joints; @p bind sets what a batch needs
        /// besides its mesh and instances. @p cut may split a batch to draw something else inside it: it is given the batch and a function that
        /// draws what is left of it up to an instance of @p instances, after which it may change the state of the pass. @p part says which of
        /// the instances of a batch this pass draws, none for an empty range. @p costs, when not null, counts each draw into @p pass
        template <typename Bind, typename Cut, typename Part>
        void DrawBatches(IGpuDevice& device, const GpuFrameInstances& instances, const GpuFrameStorage& joints, Span<const InstanceBatch> draws, Bind bind, Cut cut, Part part, FrameCosts* costs,
                         FrameCostPass pass) {
            if (instances.Empty()) {
                return;
            }
            if (!joints.Empty()) {
                device.SetFrameStorage(joints);
            }
            for (const InstanceBatch& draw : draws) {
                // Without memory for the joint matrices a skinned mesh has no pose to be drawn in
                if (draw.skinned && joints.Empty()) {
                    continue;
                }
                const InstanceRange range = part(draw);
                uint32_t first = range.first;
                const auto drawUpTo = [&](uint32_t end) {
                    if (end <= first) {
                        return;
                    }
                    bind(draw);
                    device.SetVertexBuffer(draw.mesh->GetVertexBuffer());
                    device.SetIndexBuffer(draw.mesh->GetIndexBuffer(), Mesh::GetIndexType());
                    device.SetFrameInstances(instances, first);
                    device.DrawIndexedInstanced(draw.mesh->IndexCount(), 0, 0, end - first);
                    if (costs != nullptr) {
                        costs->CountBatch(pass, draw, first, end - first);
                    }
                    first = end;
                };
                cut(draw, drawUpTo);
                drawUpTo(range.end);
            }
        }

        /// One instanced draw per group of @p draws from the buffers of @p sets; @p bind sets what a set needs besides its mesh and instances,
        /// once for the groups of one set, given the first draw of it. A group @p takes says no to is not this pass's. @p costs and @p pass as
        /// for DrawBatches()
        template <typename Bind, typename Takes>
        void DrawSetGroups(IGpuDevice& device, Span<const InstanceSet> sets, Span<const InstanceSetDraw> draws, Bind bind, Takes takes, FrameCosts* costs, FrameCostPass pass) {
            const InstanceSet* bound = nullptr;
            for (const InstanceSetDraw& draw : draws) {
                if (!takes(draw)) {
                    continue;
                }
                const InstanceSet& set = sets[draw.set];
                if (&set != bound) {
                    bind(draw);
                    device.SetVertexBuffer(set.mesh->GetVertexBuffer());
                    device.SetIndexBuffer(set.mesh->GetIndexBuffer(), Mesh::GetIndexType());
                    bound = &set;
                }
                device.SetInstanceBuffer(*set.instances, sizeof(InstanceData), draw.firstInstance);
                device.DrawIndexedInstanced(set.mesh->IndexCount(), 0, 0, draw.instanceCount);
                if (costs != nullptr) {
                    costs->CountSet(pass, draw, *set.mesh);
                }
            }
        }

        /// The Draw block of a fading set, whose pipeline is bound already
        void SetFadeConstants(IGpuDevice& device, const Vec3& cameraPosition, const LodFadeBorders& borders) {
            const LodFadeConstants constants = MakeLodFadeConstants(cameraPosition, borders);
            device.SetConstants(ConstantsSlot::Draw, BytesOf(constants));
        }

        /// The sky pass: the full-screen triangle over the open pass, behind everything the pass draws next
        void DrawSky(IGpuDevice& device, IGpuPipeline& pipeline, ITexture& environmentTexture, const SkyConstants& constants, uint32_t width, uint32_t height) {
            device.SetPipeline(pipeline);
            SetFrameConstants(device, constants);
            BindEnvironment(device, kLitTextureSlot, environmentTexture);
            DrawFullScreenTriangle(device, width, height);
        }

    }  // namespace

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
        _previousDepthFailureReported = false;
        _shadowDepthPipelines = {};
        _skyPipelines = {};
        _billboardPipelines = {};
        _billboardCorners = {};
        _billboardIndices = {};
        _decalPass.Reset();
        _decalFailureReported = false;
        _reflections.Reset();
        _reflectionFailureReported = false;
        _litPipelines = {};
        _materialPipelines.Clear();
        _post.Reset();
        _motion.Reset();
        _temporal.Drop();
        _blurredMovement = false;
        _upscale.Reset();
        _ambientOcclusion.Reset();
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
        if (!wanted) {
            _previousDepth = {};
            _previousDepthFailureReported = false;
            return false;
        }
        if (!_previousDepth || _previousDepth->GetWidth() != size.width || _previousDepth->GetHeight() != size.height) {
            _previousDepth = device.CreateDepthTexture(size.width, size.height);
        }
        if (!_previousDepth) {
            if (!_previousDepthFailureReported) {
                _previousDepthFailureReported = true;
                LOG_WARNING("Renderer3D: the temporal anti-aliasing is not drawn: no depth texture of {} x {}", size.width, size.height);
            }
            return false;
        }
        _previousDepthFailureReported = false;
        return true;
    }

    bool Renderer3D::PrepareUpscale(IRenderer& renderer, IGpuDevice& device, uint32_t width, uint32_t height, float scale) {
        if (!UpscalePass::IsScaled(scale)) {
            _upscale.Release();
            _upscaleFailureReported = false;
            return false;
        }
        const std::expected<void, String> prepared = _upscale.Prepare(renderer, device, width, height, scale);
        if (prepared) {
            _upscaleFailureReported = false;
            return true;
        }
        _upscale.Release();
        if (!_upscaleFailureReported) {
            _upscaleFailureReported = true;
            LOG_WARNING("Renderer3D: the render scale {} is not applied, the picture is drawn at the whole size: {}", scale, prepared.error());
        }
        return false;
    }

    const Environment3D* Renderer3D::FindWellFormedEnvironment(const Scene3D& scene) {
        if (!scene.environment) {
            _environmentFailureReported = false;
            return nullptr;
        }
        const StringView problem = EnvironmentProblem(*scene.environment);
        if (problem.empty()) {
            _environmentFailureReported = false;
            return &*scene.environment;
        }
        if (!_environmentFailureReported) {
            _environmentFailureReported = true;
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

    IGpuPipeline* Renderer3D::PrepareSky(IGpuDevice& device, ColorFormat format) {
        IntrusivePtr<IGpuPipeline>& pipeline = _skyPipelines[FormatIndex(format)];
        if (!pipeline) {
            if (std::expected<void, String> made = MakePipeline(device, MakeSkyPipelineDesc(format), pipeline); !made) {
                if (!_skyFailureReported) {
                    _skyFailureReported = true;
                    LOG_WARNING("Renderer3D: the sky is not drawn, the background is the clear colour: {}", made.error());
                }
                return nullptr;
            }
        }
        _skyFailureReported = false;
        return pipeline.Get();
    }

    bool Renderer3D::PrepareTonemap(IRenderer& renderer, IGpuDevice& device, uint32_t width, uint32_t height, const PostSettings& settings) {
        if (settings.tonemap == Tonemap::None) {
            return false;
        }
        const std::expected<void, String> prepared = _post.Prepare(renderer, device, width, height, settings);
        if (prepared) {
            _postFailureReported = false;
            return true;
        }
        if (!_postFailureReported) {
            _postFailureReported = true;
            LOG_WARNING("Renderer3D: the tonemap {} is not drawn, the picture is not tonemapped: {}", EnumUtils<Tonemap>::ToString(settings.tonemap), prepared.error());
        }
        return false;
    }

    bool Renderer3D::PrepareMotion(IRenderer& renderer, IGpuDevice& device, const RenderSize& size, const Scene3D& scene, float aspect, Span<const uint8_t> visibility, bool wanted,
                                   MotionGeometry& geometry) {
        if (!wanted) {
            _motion.Release();
            _temporal.Drop();
            _motionFailureReported = false;
            _motionPartFailureReported = false;
            return false;
        }
        const std::expected<void, String> prepared = _motion.Prepare(renderer, device, size.width, size.height);
        if (prepared) {
            const Optional<uint64_t>& key = scene.temporal.frame;
            const TemporalMoment moment{key ? *key : ++_renderCount, !key, scene.temporal.cut, size.width, size.height, scene.temporal.seconds};
            _temporalKey = moment.frame;
            _temporalStep = _temporal.Advance(moment, CameraView{scene.camera, aspect}, geometry.wind);
            _motionHistory.Begin(_temporalStep);
            geometry.previousWind = _temporal.PreviousWind();
            _motionBatches.Build({scene.instances.data(), scene.instances.size()}, visibility, _motionHistory);
            const std::expected<void, String> objects = _motion.PrepareObjects(device, _motionBatches, geometry);
            if (!objects && !_motionPartFailureReported) {
                _motionPartFailureReported = true;
                LOG_WARNING("Renderer3D: a part of the motion vectors is not drawn: {}", objects.error());
            }
            _motionFailureReported = false;
            return true;
        }
        _motion.Release();
        _temporal.Drop();
        if (!_motionFailureReported) {
            _motionFailureReported = true;
            LOG_WARNING("Renderer3D: the motion vectors are not drawn: {}", prepared.error());
        }
        return false;
    }

    void Renderer3D::FollowShaderReplacements(IGpuDevice& device) {
        const ShaderLibrary& library = CoreManager::GetShaderLibrary();
        const uint64_t revision = library.GetRevision();
        if (revision == _shaderRevision) {
            return;
        }
        for (Array<Array<IntrusivePtr<IGpuPipeline>, kLitVariantCount>, 2>& byFormat : _litPipelines) {
            for (Array<IntrusivePtr<IGpuPipeline>, kLitVariantCount>& pipelines : byFormat) {
                for (IntrusivePtr<IGpuPipeline>& pipeline : pipelines) {
                    RemakeIfShaderReplaced(device, library, _shaderRevision, pipeline);
                }
            }
        }
        for (IntrusivePtr<IGpuPipeline>& pipeline : _shadowDepthPipelines) {
            RemakeIfShaderReplaced(device, library, _shaderRevision, pipeline);
        }
        for (IntrusivePtr<IGpuPipeline>& pipeline : _skyPipelines) {
            RemakeIfShaderReplaced(device, library, _shaderRevision, pipeline);
        }
        for (Array<IntrusivePtr<IGpuPipeline>, kBlendModeCount>& byFormat : _billboardPipelines) {
            for (IntrusivePtr<IGpuPipeline>& pipeline : byFormat) {
                RemakeIfShaderReplaced(device, library, _shaderRevision, pipeline);
            }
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
            if (!pipeline) {
                if (std::expected<void, String> made = MakePipeline(device, MakeBillboardPipelineDesc(draw.blend, format), pipeline); !made) {
                    return made;
                }
            }
        }
        if (!_billboardCorners) {
            const Span<const std::byte> bytes = BytesOf(kBillboardCorners);
            _billboardCorners = device.CreateBuffer({BufferUsage::Vertex, static_cast<uint32_t>(bytes.size()), ShaderIds::particle3D}, bytes);
        }
        if (!_billboardIndices) {
            const Span<const std::byte> bytes = BytesOf(kBillboardIndices);
            _billboardIndices = device.CreateBuffer({BufferUsage::Index, static_cast<uint32_t>(bytes.size()), ShaderIds::particle3D}, bytes);
        }
        if (!_billboardCorners || !_billboardIndices) {
            return std::unexpected(String("Renderer3D: no buffer for the quad of the billboards"));
        }
        return {};
    }

    bool Renderer3D::PrepareDecals(IGpuDevice& device, bool wanted, bool shadowed, ColorFormat format) {
        if (!wanted) {
            _decalFailureReported = false;
            return false;
        }
        const std::expected<void, String> prepared = _decalPass.Prepare(device, _decals.Draws(), shadowed, format);
        if (prepared) {
            _decalFailureReported = false;
            return true;
        }
        if (!_decalFailureReported) {
            _decalFailureReported = true;
            LOG_WARNING("Renderer3D: the decals are not drawn: {}", prepared.error());
        }
        return false;
    }

    bool Renderer3D::PrepareReflections(IRenderer& renderer, IGpuDevice& device, const RenderSize& size, float maxRoughness, bool wanted) {
        if (!wanted || !_reflections.Select(_batches.LitDraws(), _batches.Instances(), _batches.TranslucentBegin(), maxRoughness)) {
            _reflections.Release();
            _reflectionFailureReported = false;
            return false;
        }
        const std::expected<void, String> prepared = _reflections.Prepare(renderer, device, size.width, size.height);
        if (prepared) {
            _reflectionFailureReported = false;
            return true;
        }
        _reflections.Release();
        if (!_reflectionFailureReported) {
            _reflectionFailureReported = true;
            LOG_WARNING("Renderer3D: the screen-space reflections are not drawn: {}", prepared.error());
        }
        return false;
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
        if (draw.doubleSided) {
            desc.cullMode = CullMode::None;
        }
        return MakePipeline(device, desc, pipeline);
    }

    std::expected<LitBinding, String> Renderer3D::PrepareLitBinding(IGpuDevice& device, const InstanceBatch& draw, bool shadowed, ColorFormat format) {
        const size_t variant = LitVariantOf(draw);
        LitBinding binding;
        if (const MaterialResource* const material = draw.material) {
            if (!material->GetShader().Empty()) {
                binding = _materialPipelines.FindOwnShader(device, *material, draw.skinned, shadowed, _cascades.count > 0, draw.doubleSided, format);
            }
            if (binding.pipeline == nullptr) {
                binding.pipeline = _materialPipelines.FindSurface(device, *material, MakeLitVariantDesc(shadowed, variant, format), variant, shadowed, draw.doubleSided);
            }
        }
        if (binding.pipeline == nullptr) {
            IntrusivePtr<IGpuPipeline>& pipeline = _litPipelines[FormatIndex(format)][shadowed ? 1 : 0][variant];
            if (!pipeline) {
                if (std::expected<void, String> made = MakePipeline(device, MakeLitVariantDesc(shadowed, variant, format), pipeline); !made) {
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
        PassPipeline pipeline(device, BytesOf(frame));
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
        if (!(AmbientOcclusionStrengthOf(settings) > 0.0f)) {
            _ambientOcclusion.Reset();
            _ambientOcclusionFailureReported = false;
            return false;
        }
        std::expected<void, String> prepared = _ambientOcclusion.Prepare(renderer, device, size.width, size.height, settings);
        if (prepared) {
            prepared = PrepareOccluders(device, sets);
        }
        if (prepared) {
            _ambientOcclusionFailureReported = false;
            return true;
        }
        if (!_ambientOcclusionFailureReported) {
            _ambientOcclusionFailureReported = true;
            LOG_WARNING("Renderer3D: the ambient occlusion is not drawn, the picture has none: {}", prepared.error());
        }
        return false;
    }

    std::expected<void, String> Renderer3D::PrepareOccluders(IGpuDevice& device, Span<const InstanceSet> sets) {
        _occluderDraws.clear();
        const uint32_t translucentBegin = _batches.TranslucentBegin();
        for (const InstanceBatch& draw : _batches.LitDraws()) {
            // The share of an instance that fades is dropped by the lit shaders alone: a depth shader would draw it whole
            if (draw.fades || draw.firstInstance >= translucentBegin) {
                continue;
            }
            InstanceBatch occluder = draw;
            // A run of one binding may reach into the see-through instances
            occluder.instanceCount = std::min(draw.instanceCount, translucentBegin - draw.firstInstance);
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
        _ambientOcclusion.Record(device, SceneDepth{&_ambientOcclusion.Depth(), camera.nearPlane, camera.farPlane, std::tan(camera.fovYRadians * 0.5f), aspect});
    }

    void Renderer3D::BindOcclusion(IGpuDevice& device, uint32_t slot, bool occluded) {
        if (occluded) {
            device.SetTargetTexture(slot, _ambientOcclusion.Result());
        } else {
            device.SetTexture(slot, *_white);
        }
    }

    void Renderer3D::BindMaterial(IGpuDevice& device, const InstanceBatch& draw, const LitBinding& binding, bool shadowed, ITexture& environmentTexture, bool occluded) {
        const MaterialResource& material = *draw.material;
        if (const Span<const uint8_t> block = material.GetConstants(); !block.empty()) {
            device.SetConstants(ConstantsSlot::Draw, BytesOfAll(block));
        }
        for (uint32_t slot = 0; slot < binding.textureCount; ++slot) {
            const PoolString name = binding.textureNames[slot];
            if (shadowed && name == ShadowTextureNames::shadowMap) {
                device.SetDepthTexture(slot, *_shadowMap);
                continue;
            }
            if (name == EnvironmentTextureNames::environmentMap) {
                BindEnvironment(device, slot, environmentTexture);
                continue;
            }
            if (name == AmbientOcclusionTextureNames::ambientOcclusionMap) {
                BindOcclusion(device, slot, occluded);
                continue;
            }
            // The instance's maps are the material's where it has none of its own (MaterialResource::Apply()), which leaves off a map lying
            // elsewhere than the colour: such a map is never fetched from the material here
            ITexture* texture = nullptr;
            TextureWrapping wrap;
            if (name == SurfaceTextureNames::normalMap) {
                texture = draw.normalMap;
                wrap = draw.wraps.normal;
            } else if (name == SurfaceTextureNames::metallicRoughnessMap) {
                texture = draw.metallicRoughnessMap;
                wrap = draw.wraps.metallicRoughness;
            } else if (name == SurfaceTextureNames::occlusionMap) {
                texture = draw.occlusionMap;
                wrap = draw.wraps.occlusion;
            } else if (name == SurfaceTextureNames::emissiveMap) {
                texture = draw.emissiveMap;
                wrap = draw.wraps.emissive;
            } else if (name == SurfaceTextureNames::baseColor && draw.texture != nullptr) {
                texture = draw.texture;
                wrap = draw.wraps.baseColor;
            } else {
                texture = material.FindTexture(name);
                wrap = material.FindWrapping(name);
            }
            BindMeshTexture(device, slot, texture, wrap);
        }
    }

    void Renderer3D::BindMeshTexture(IGpuDevice& device, uint32_t slot, ITexture* texture, const TextureWrapping& wrap) {
        if (texture == nullptr) {
            device.SetTexture(slot, *_white);
            return;
        }
        device.SetTexture(slot, *texture, TextureSampling{.wrap = wrap, .anisotropy = _anisotropy});
    }

    std::expected<void, String> Renderer3D::Render(IRenderer& renderer, const Scene3D& scene, const PassDesc& base) {
        // A request is for this call alone, whatever comes of it
        const IntrusivePtr<FrameCosts> costs = std::move(_frameCosts);
        // Only a picture that gets as far as its moment says whether it holds a streak
        _blurredMovement = false;
        const bool hasMeshes = std::any_of(scene.instances.begin(), scene.instances.end(), [](const MeshInstance& instance) { return instance.mesh != nullptr; });
        const Span<const InstanceSet> sets{scene.instanceSets.data(), scene.instanceSets.size()};
        const bool hasSets = std::any_of(sets.begin(), sets.end(), InstanceSetDraws::IsDrawable);
        const bool hasBillboards = std::any_of(scene.billboardGroups.begin(), scene.billboardGroups.end(), [](const BillboardGroup& group) { return !group.billboards.empty(); });
        if (!hasMeshes && !hasSets && !hasBillboards) {
            _temporal.Drop();
            _post.DropTemporal();
            if (costs) {
                costs->Finish();
            }
            return {};
        }
        // Without a mesh or a set nothing casts a shadow or takes one
        const Optional<DirectionalShadow> shadow = hasMeshes || hasSets ? scene.light.shadow : Optional<DirectionalShadow>{};
        if (shadow) {
            if (std::expected<void, String> checked = CheckShadow(scene.light, *shadow, scene.camera); !checked) {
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
        const uint32_t outputWidth = static_cast<uint32_t>(width);
        const uint32_t outputHeight = static_cast<uint32_t>(height);
        // The size the picture is drawn at counts pixels alone: every aspect below stays that of the output
        const std::expected<RenderSize, String> size = Prepare(renderer, gpu, outputWidth, outputHeight, scene.renderScale);
        if (!size) {
            return std::unexpected(size.error());
        }
        FollowShaderReplacements(gpu);
        _anisotropy = ClampAnisotropy(scene.anisotropy, gpu.GetMaxAnisotropy());
        // The fit of the cascades and the culling both take the boxes of the instances
        const bool cascaded = shadow && shadow->cascades > 0;
        if (_cullingEnabled || cascaded) {
            MeasureBounds(scene);
        }
        const WindConstants wind = MakeWindConstants(scene.wind);
        InstanceSetDraws::View setView{
            .cameraPosition = scene.camera.position, .tanHalfFovY = std::tan(scene.camera.fovYRadians * 0.5f), .shadow = shadow.has_value(), .windFactor = MaxWindFactor(wind)};
        _cascades = cascaded ? FitCascades(scene, width / height, setView) : ShadowCascades{};
        CulledCounts culled;
        Span<const uint8_t> visibility;
        const bool culls = _cullingEnabled && hasMeshes;
        if (culls) {
            culled = Cull(scene, width / height);
        }
        const bool faded = ApplyFades({scene.instances.data(), scene.instances.size()}, culls, shadow.has_value());
        // Else every instance has both bits (with no light the shadow-map bit copies the picture bit, see Cull), the case the build has a shorter path for
        if (faded || culled.picture != 0 || culled.shadowMap != 0) {
            visibility = {_visibility.data(), _visibility.size()};
        }
        const bool hasLitBillboards = std::any_of(scene.billboardGroups.begin(), scene.billboardGroups.end(), [](const BillboardGroup& group) { return group.lit && !group.billboards.empty(); });
        // A decal with nothing to lie on is not looked at
        const Span<const Decal> decals = hasMeshes || hasSets ? Span<const Decal>{scene.decals.data(), scene.decals.size()} : Span<const Decal>{};
        const bool choosesLights = (hasMeshes || hasLitBillboards || !decals.empty()) && !scene.localLights.empty();
        _objectLights.clear();
        if (choosesLights) {
            ChooseLights(scene, width / height);
        }
        Optional<Frustum> decalView;
        if (_cullingEnabled && !decals.empty()) {
            decalView = Frustum::FromViewProjection(ViewProjection(scene.camera, width / height));
        }
        _decals.Build(decals, decalView, scene.camera.position, choosesLights ? &_lightSelection : nullptr);
        // Only a picture with a decal in view draws what takes none apart
        _batches.Build({scene.instances.data(), scene.instances.size()}, visibility, {_objectLights.data(), _objectLights.size()}, !_decals.Draws().empty());
        Array<Frustum, kMaxShadowCascades> lightFrustums{};
        if (_cullingEnabled && hasSets) {
            setView.camera = Frustum::FromViewProjection(ViewProjection(scene.camera, width / height));
            setView.light = {lightFrustums.data(), LightFrustums(scene, lightFrustums)};
        }
        _setDraws.Build(sets, setView);
        const CameraBasis camera = BasisOf(scene.camera);
        _billboards.Build({scene.billboardGroups.data(), scene.billboardGroups.size()}, scene.camera.position, camera.forward);
        // Everything is made before anything is recorded, so that a failure records nothing
        const bool tonemapped = PrepareTonemap(renderer, gpu, size->width, size->height, scene.post);
        const ColorFormat format = tonemapped ? ColorFormat::Rgba16Float : ColorFormat::Output;
        if (std::expected<void, String> made = PreparePipelines(gpu, sets, shadow.has_value(), format); !made) {
            return made;
        }
        if (std::expected<void, String> made = PrepareBillboards(gpu, format); !made) {
            return made;
        }
        const uint32_t translucentBegin = _batches.TranslucentBegin();
        const auto setTakesDecals = [sets](const InstanceSetDraw& draw) { return sets[draw.set].receiveDecals && InstanceBatches::IsOpaque(sets[draw.set].material); };
        const auto batchTakesDecals = [translucentBegin](const InstanceBatch& draw) { return !draw.refusesDecals && draw.firstInstance < translucentBegin; };
        const bool decalsSeen = !_decals.Draws().empty() && (std::any_of(_setDraws.LitDraws().begin(), _setDraws.LitDraws().end(), setTakesDecals) ||
                                                             std::any_of(_batches.LitDraws().begin(), _batches.LitDraws().end(), batchTakesDecals));
        bool decalled = PrepareDecals(gpu, decalsSeen, shadow.has_value(), format);
        // Without a mesh or a set there is nothing that occludes or is occluded
        const bool occluded = PrepareAmbientOcclusion(renderer, gpu, sets, *size, hasMeshes || hasSets ? scene.ambientOcclusion : AmbientOcclusionSettings{});
        // They read the lit picture from the chain's float target, and a view in the picture's place shows none
        const bool reflected =
            PrepareReflections(renderer, gpu, *size, scene.screenReflections.maxRoughness, tonemapped && _post.View() == PostView::Picture && IsScreenReflectionOn(scene.screenReflections));
        const Environment3D* const skyEnvironment = FindSkyEnvironment(scene);
        IGpuPipeline* const skyPipeline = skyEnvironment != nullptr ? PrepareSky(gpu, format) : nullptr;
        if (shadow) {
            if (std::expected<void, String> made = PrepareShadowMap(gpu, shadow->resolution); !made) {
                return made;
            }
        }

        // A view replaces the anti-aliasing with the rest of the chain, which then makes none of it
        const bool antiAliases = PreparePreviousDepth(gpu, *size, tonemapped && _post.TemporalActive());
        // The blur asks for the motion alone: no jitter and no previous depth
        const bool blurAsked = tonemapped && _post.MotionBlurActive();
        const bool wantsMotion = tonemapped && (_post.View() == PostView::Motion || antiAliases || blurAsked);
        // What the motion pass draws again of the lit pass; its blocks of the frame are filled in once they are added
        MotionGeometry redrawn{.sets = sets,
                               .setDraws = _setDraws.LitDraws(),
                               .setBindings = _setDraws.Bindings(),
                               .wind = wind,
                               .litDraws = _batches.LitDraws(),
                               .translucentBegin = _batches.TranslucentBegin(),
                               .billboards = _billboards.Draws(),
                               .billboardCorners = _billboardCorners.Get(),
                               .billboardIndices = _billboardIndices.Get(),
                               .cameraRight = camera.right,
                               .cameraUp = camera.up,
                               .white = _white.Get()};
        const bool moves = PrepareMotion(renderer, gpu, *size, scene, width / height, visibility, wantsMotion, redrawn);
        // Without motion vectors there is nothing to follow the history by, and a camera that jitters with nothing to blend it away would shake
        const bool blends = antiAliases && moves;
        const bool changed = moves && (!SameView(_temporal.Current(), _temporal.Previous()) || !_motionBatches.Draws().empty());
        _blurredMovement = blurAsked && changed;
        Vec2 jitter;
        if (blends) {
            const Vec2 offset = JitterOfKey(_temporalKey);
            jitter = Vec2{offset.x / static_cast<float>(size->width), offset.y / static_cast<float>(size->height)};
            if (_post.AdvanceTemporal(_temporalStep, jitter, changed)) {
                std::swap(_depth, _previousDepth);
            }
        } else {
            _post.DropTemporal();
        }

        renderer.CountCulled(culled.picture + _setDraws.CulledInstances(), culled.shadowMap + _setDraws.CulledShadowInstances());
        renderer.CountGrouped(_setDraws.DrawnInstances());
        if (choosesLights) {
            renderer.CountLights(static_cast<uint32_t>(_lightSelection.PictureLights().size()), _lightSelection.DroppedLights(), _lightSelection.LimitedObjects());
        }
        // An empty block is an error: with everything culled there is none, and the passes still open, so that the color load op is carried out
        GpuFrameInstances instances;
        GpuFrameStorage joints;
        GpuFrameInstances billboards;
        GpuFrameInstances decalInstances;
        {
            BE_PROFILE_SCOPE("Renderer3D::Upload");
            if (const Span<const InstanceData> data = _batches.Instances(); !data.empty()) {
                instances = gpu.AddFrameInstances(BytesOfAll(data), sizeof(InstanceData));
            }
            if (const Span<const Mat4> poses = _batches.Joints(); !poses.empty()) {
                joints = gpu.AddFrameStorage(BytesOfAll(poses), kJointStorageStride);
            }
            if (const Span<const BillboardInstance> data = _billboards.Instances(); !data.empty()) {
                billboards = gpu.AddFrameInstances(BytesOfAll(data), sizeof(BillboardInstance));
            }
            if (decalled) {
                decalInstances = gpu.AddFrameInstances(BytesOfAll(_decals.Instances()), sizeof(DecalInstanceData));
                decalled = !decalInstances.Empty();
            }
        }
        redrawn.instances = instances;
        redrawn.joints = joints;
        redrawn.billboardInstances = billboards;
        if (costs) {
            costs->ReadBatches(_batches, visibility);
        }

        LitFrameConstants frame;
        if (choosesLights) {
            const Span<const LocalLightData> lights = _lightSelection.PictureLights();
            std::copy(lights.begin(), lights.end(), frame.localLights.begin());
        }
        ShadowedFrameConstants& shadowed = frame.shadowed;
        shadowed.lit = MakeFrameConstants(scene, width / height);
        shadowed.lit.viewProjection = JitteredProjection(shadowed.lit.viewProjection, jitter);
        frame.cameraPosition = Vec4(scene.camera.position, 1.0f);
        frame.wind = wind.wind;
        frame.windPhase = wind.windPhase;
        frame.ambientOcclusion = Vec4{1.0f / static_cast<float>(size->width), 1.0f / static_cast<float>(size->height), occluded ? 1.0f : 0.0f, 0.0f};
        const Environment3D* const environment = FindUsableEnvironment(scene);
        FillEnvironmentConstants(environment, scene.fog, frame);
        ITexture& environmentTexture = environment != nullptr ? *environment->specular : *_white;
        if (shadow) {
            const float texel = 1.0f / static_cast<float>(shadow->resolution);
            if (cascaded) {
                shadowed.lightViewProjection = _cascades.base;
                shadowed.shadowParams = Vec4(texel, 0.0f, static_cast<float>(_cascades.count), 0.0f);
                frame.cascades = _cascades.sampling;
            } else {
                shadowed.lightViewProjection = LightViewProjection(scene.light, *shadow);
                shadowed.shadowParams = Vec4(texel, shadow->bias / (2.0f * shadow->radius), 0.0f, 0.0f);
            }
            DrawShadowMap(gpu, instances, joints, sets, scene.camera.position, shadowed.lightViewProjection, wind, shadow->resolution, costs.Get());
        }
        if (occluded) {
            DrawAmbientOcclusion(gpu, instances, joints, sets, scene.camera, width / height, wind, jitter);
        }

        // Where the finished picture goes: the caller's target, or that of the upscale, which is stretched over it at the end
        PassDesc output = base;
        if (size->scaled) {
            output.target = &_upscale.ColorTarget();
        }
        PassDesc pass = output;
        if (tonemapped) {
            pass.target = &_post.ColorTarget();
        }
        if (tonemapped || size->scaled) {
            // A target of the renderer's own starts as the output would have: with the caller's clear colour, else with what the frame starts with
            pass.colorLoadOp = PassLoadOp::Clear;
            pass.clearColor = base.colorLoadOp == PassLoadOp::Clear ? base.clearColor : renderer.GetOutputClearColor();
        }
        pass.depth = PassDepth{_depth.Get(), PassLoadOp::Clear, 1.0f};
        gpu.BeginPass(pass);
        if (skyPipeline != nullptr) {
            // Before the shadow map is bound: the sky pipeline reads one texture
            DrawSky(gpu, *skyPipeline, *skyEnvironment->specular, MakeSkyConstants(scene, width / height, jitter), size->width, size->height);
            if (costs) {
                costs->CountOther(FrameCostPass::Main, 1);
            }
        }
        if (shadow) {
            gpu.SetDepthTexture(kShadowTextureSlot, *_shadowMap);
        }
        const uint32_t firstMapSlot = shadow ? kShadowedFirstMapSlot : kFirstMapSlot;
        const Span<const InstanceBatch> draws = _batches.LitDraws();
        PassPipeline pipeline(gpu, BytesOf(frame));
        bool shadowSlotTaken = false;  // a material's shader may put a texture of its own where the surface shaders read the shadow map
        // @p inDepth: the batch is one of those the depth pass of the ambient occlusion draws, so the occlusion of its pixels is its own
        const auto bindBatch = [&](const InstanceBatch& draw, const LitBinding& binding, bool inDepth) {
            pipeline.Use(*binding.pipeline);
            const bool takesOcclusion = occluded && inDepth;
            if (binding.ownShader) {
                BindMaterial(gpu, draw, binding, shadow.has_value(), environmentTexture, takesOcclusion);
                shadowSlotTaken = true;
                return;
            }
            if (shadow && shadowSlotTaken) {
                gpu.SetDepthTexture(kShadowTextureSlot, *_shadowMap);
                shadowSlotTaken = false;
            }
            BindMeshTexture(gpu, kLitTextureSlot, draw.texture, draw.wraps.baseColor);
            if (draw.surface) {
                const Array<ITexture*, kSurfaceMapCount> maps{draw.normalMap, draw.metallicRoughnessMap, draw.occlusionMap, draw.emissiveMap};
                const Array<TextureWrapping, kSurfaceMapCount> wraps{draw.wraps.normal, draw.wraps.metallicRoughness, draw.wraps.occlusion, draw.wraps.emissive};
                for (uint32_t i = 0; i < kSurfaceMapCount; ++i) {
                    BindMeshTexture(gpu, firstMapSlot + i, maps[i], wraps[i]);
                }
            }
            const uint32_t environmentSlot = draw.surface ? firstMapSlot + kSurfaceEnvironmentOffset : firstMapSlot;
            BindEnvironment(gpu, environmentSlot, environmentTexture);
            BindOcclusion(gpu, environmentSlot + 1, takesOcclusion);
        };
        const auto bindLit = [&](const InstanceBatch& draw) {
            // The depth pass leaves out the see-through instances and those that fade by their own value
            bindBatch(draw, _litBindings[static_cast<size_t>(&draw - draws.data())], !draw.fades && draw.firstInstance < _batches.TranslucentBegin());
            // The fade shader of static meshes declares the block of a set's borders, which an instance does not read
            if (draw.fades && !draw.skinned) {
                SetFadeConstants(gpu, scene.camera.position, {});
            }
        };

        // The billboards are drawn far to near: those drawn so far, and the draw that holds the next one
        const float pictureLights = choosesLights ? static_cast<float>(_lightSelection.PictureLights().size()) : 0.0f;
        uint32_t billboardsDrawn = 0;
        size_t billboardDraw = 0;
        const auto drawBillboardsUpTo = [&](uint32_t end) {
            while (billboardsDrawn < end) {
                const BillboardDraw& draw = _billboards.Draws()[billboardDraw];
                const uint32_t drawEnd = draw.firstInstance + draw.instanceCount;
                const uint32_t last = std::min(drawEnd, end);
                pipeline.Use(*_billboardPipelines[FormatIndex(format)][static_cast<size_t>(draw.blend)]);
                const BillboardDrawConstants constants{Vec4{camera.right, 0.0f}, Vec4{camera.up, 0.0f}, Vec4{draw.lit ? 1.0f : 0.0f, pictureLights, 0.0f, 0.0f}, BillboardFogShares(draw.blend)};
                gpu.SetConstants(ConstantsSlot::Draw, BytesOf(constants));
                gpu.SetTexture(kLitTextureSlot, draw.texture != nullptr ? *draw.texture : *_white);
                gpu.SetVertexBuffer(*_billboardCorners);
                gpu.SetIndexBuffer(*_billboardIndices, IndexType::Uint16);
                gpu.SetFrameInstances(billboards, billboardsDrawn);
                gpu.DrawIndexedInstanced(static_cast<uint32_t>(kBillboardIndices.size()), 0, 0, last - billboardsDrawn);
                if (costs) {
                    costs->CountBillboards(last - billboardsDrawn);
                }
                billboardsDrawn = last;
                if (last == drawEnd) {
                    ++billboardDraw;
                }
            }
        };
        // A translucent mesh writes depth, so what is behind it has to be on the picture before it is: its depth is that of its box's centre
        const auto depthOf = [&](uint32_t listIndex) {
            const MeshInstance& instance = scene.instances[listIndex];
            const Optional<Aabb> box = _cullingEnabled ? MeasuredBounds(listIndex) : WorldBounds(instance);
            const Vec3 center = box ? CenterExtentsOf(*box).center : instance.model.TransformPoint({});
            return Dot(center - scene.camera.position, camera.forward);
        };
        const auto cutByBillboards = [&](const InstanceBatch& draw, const auto& drawMeshesUpTo) {
            if (billboards.Empty()) {
                return;
            }
            const uint32_t translucentBegin = _batches.TranslucentBegin();
            for (uint32_t i = std::max(draw.firstInstance, translucentBegin); i < draw.firstInstance + draw.instanceCount; ++i) {
                const uint32_t behind = _billboards.CountFartherThan(depthOf(_batches.TranslucentInstances()[i - translucentBegin]));
                if (behind > billboardsDrawn) {
                    drawMeshesUpTo(i);
                    drawBillboardsUpTo(behind);
                }
            }
        };
        const auto bindSet = [&](const InstanceSetDraw& draw) {
            const InstanceBatch& binding = _setDraws.Bindings()[draw.set];
            bindBatch(binding, _setBindings[draw.set], InstanceBatches::IsOpaque(sets[draw.set].material));
            if (binding.fades) {
                SetFadeConstants(gpu, scene.camera.position, draw.fade);
            }
        };
        // The same target and depth again, as the passes before left them
        const auto continuePicture = [&] {
            PassDesc rest = pass;
            rest.colorLoadOp = PassLoadOp::Load;
            rest.depth->loadOp = PassLoadOp::Load;
            gpu.BeginPass(rest);
            pipeline.Restart();
            if (shadow) {
                gpu.SetDepthTexture(kShadowTextureSlot, *_shadowMap);
                shadowSlotTaken = false;
            }
        };
        // Reflections lie on the opaque picture, so with them what is see-through is drawn over them in a pass of its own
        const auto setIsSeeThrough = [sets](const InstanceSetDraw& draw) { return !InstanceBatches::IsOpaque(sets[draw.set].material); };
        const bool seeThroughLater =
            reflected && (!_batches.TranslucentInstances().empty() || !billboards.Empty() || std::any_of(_setDraws.LitDraws().begin(), _setDraws.LitDraws().end(), setIsSeeThrough));
        if (decalled) {
            DrawSetGroups(gpu, sets, _setDraws.LitDraws(), bindSet, setTakesDecals, costs.Get(), FrameCostPass::Main);
            // A batch may reach into the see-through instances, which are drawn over the decals
            DrawBatches(
                gpu, instances, joints, draws, bindLit, kDrawUncut,
                [&](const InstanceBatch& draw) {
                    const uint32_t end = draw.firstInstance + draw.instanceCount;
                    return InstanceRange{draw.firstInstance, draw.refusesDecals ? draw.firstInstance : std::clamp(translucentBegin, draw.firstInstance, end)};
                },
                costs.Get(), FrameCostPass::Main);
            gpu.EndPass();

            DecalPassInput input;
            input.pass = pass;
            input.depth = _depth.Get();
            input.shadowMap = shadow ? _shadowMap.Get() : nullptr;
            input.occlusion = occluded ? &_ambientOcclusion.Result() : nullptr;
            input.environment = &environmentTexture;
            input.white = _white.Get();
            input.frame = &frame;
            input.constants.camera = {scene.camera.nearPlane, scene.camera.farPlane, std::tan(scene.camera.fovYRadians * 0.5f), width / height,
                                      Vec2{1.0f / static_cast<float>(size->width), 1.0f / static_cast<float>(size->height)}};
            input.constants.right = Vec4(camera.right, jitter.x);
            input.constants.up = Vec4(camera.up, jitter.y);
            input.constants.forward = Vec4(camera.forward, 0.0f);
            input.anisotropy = _anisotropy;
            input.format = format;
            _decalPass.Record(gpu, input, _decals.Draws(), decalInstances);
            if (costs) {
                for (const DecalDraw& draw : _decals.Draws()) {
                    costs->CountOther(FrameCostPass::Main, uint64_t{DecalPass::kBoxTriangles} * draw.instanceCount);
                }
            }

            continuePicture();
        }
        DrawSetGroups(
            gpu, sets, _setDraws.LitDraws(), bindSet, [&](const InstanceSetDraw& draw) { return (!decalled || !setTakesDecals(draw)) && !(seeThroughLater && setIsSeeThrough(draw)); }, costs.Get(),
            FrameCostPass::Main);
        const auto cutNow = [&](const InstanceBatch& draw, const auto& drawMeshesUpTo) {
            if (!seeThroughLater) {
                cutByBillboards(draw, drawMeshesUpTo);
            }
        };
        DrawBatches(
            gpu, instances, joints, draws, bindLit, cutNow,
            [&](const InstanceBatch& draw) {
                InstanceRange range = kWholeBatch(draw);
                const uint32_t seeThrough = std::clamp(translucentBegin, range.first, range.end);
                if (decalled && !draw.refusesDecals) {
                    range.first = seeThrough;
                }
                if (seeThroughLater) {
                    range.end = seeThrough;
                }
                return range;
            },
            costs.Get(), FrameCostPass::Main);
        if (!seeThroughLater) {
            drawBillboardsUpTo(billboards.count);
        }
        gpu.EndPass();

        if (reflected) {
            ScreenReflectionInput input;
            input.color = pass.target;
            input.depth = _depth.Get();
            input.occlusion = occluded ? &_ambientOcclusion.Result() : nullptr;
            input.environment = &environmentTexture;
            input.white = _white.Get();
            input.frame = &frame;
            input.settings = scene.screenReflections;
            input.nearPlane = scene.camera.nearPlane;
            input.farPlane = scene.camera.farPlane;
            input.tanHalfFovY = std::tan(scene.camera.fovYRadians * 0.5f);
            input.anisotropy = _anisotropy;
            _reflections.Record(gpu, input, instances);
        }
        if (seeThroughLater) {
            continuePicture();
            DrawSetGroups(gpu, sets, _setDraws.LitDraws(), bindSet, setIsSeeThrough, costs.Get(), FrameCostPass::Main);
            DrawBatches(
                gpu, instances, joints, draws, bindLit, cutByBillboards,
                [&](const InstanceBatch& draw) {
                    const uint32_t end = draw.firstInstance + draw.instanceCount;
                    return InstanceRange{std::clamp(translucentBegin, draw.firstInstance, end), end};
                },
                costs.Get(), FrameCostPass::Main);
            drawBillboardsUpTo(billboards.count);
            gpu.EndPass();
        }
        if (tonemapped) {
            const SceneDepth depth{_depth.Get(), scene.camera.nearPlane, scene.camera.farPlane, std::tan(scene.camera.fovYRadians * 0.5f), width / height};
            if (moves) {
                _motion.Record(gpu, depth, _temporal.Current(), _temporal.Previous(), _motionBatches, redrawn, jitter);
            }
            TemporalInput history;
            if (blends) {
                const Camera3D& previous = _temporal.Previous().camera;
                history = {_previousDepth.Get(), PreviousFromView(_temporal.Current(), _temporal.Previous()), previous.nearPlane, previous.farPlane};
            }
            _post.Resolve(gpu, output, &depth, moves ? &_motion.Target() : nullptr, blends ? &history : nullptr, _temporal.Interval());
        }
        if (size->scaled) {
            _upscale.Record(gpu, base, outputWidth, outputHeight);
        }
        if (costs) {
            costs->Finish();
        }
        return {};
    }

}  // namespace BECore
