#include <BECore/Renderer/IRenderTarget.h>
#include <BECore/Renderer/IRenderer.h>
#include <BECore/Renderer/Render3D/Renderer3D.h>
#include <cmath>

namespace BECore {

    namespace {

        constexpr uint32_t kLitTextureSlot = 0;
        constexpr uint32_t kShadowTextureSlot = 1;
        constexpr Vec3 kWorldUp{0.0f, 1.0f, 0.0f};
        constexpr Vec3 kSteepLightUp{0.0f, 0.0f, 1.0f};
        constexpr float kSteepLightY = 0.99f;  // a light nearer to the vertical than this has no use for the world's up
        constexpr uint8_t kWhiteByte = 255;
        constexpr uint32_t kWhitePixelBytes = 4;

        template <typename T>
        Span<const std::byte> BytesOf(const T& value) {
            return {reinterpret_cast<const std::byte*>(&value), sizeof(T)};
        }

        std::expected<void, String> EnsurePipeline(IGpuDevice& device, const PipelineDesc& desc, IntrusivePtr<IGpuPipeline>& pipeline) {
            if (pipeline) {
                return {};
            }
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

        std::expected<void, String> CheckShadow(const DirectionalLight& light, const DirectionalShadow& shadow) {
            if (!(shadow.radius > 0.0f)) {
                return std::unexpected(Format("Renderer3D: a shadow needs a radius above 0, not {}", shadow.radius));
            }
            if (shadow.resolution == 0) {
                return std::unexpected(String("Renderer3D: a shadow needs a resolution above 0"));
            }
            if (!(light.direction.LengthSquared() > 0.0f)) {
                return std::unexpected(String("Renderer3D: a light without a direction casts no shadow"));
            }
            return {};
        }

        /// One instanced draw per batch of @p draws over @p instances; @p bind adds what a pass binds besides the mesh and the instances
        template <typename Bind>
        void DrawBatches(IGpuDevice& device, const GpuFrameInstances& instances, Span<const InstanceBatch> draws, Bind bind) {
            if (instances.Empty()) {
                return;
            }
            for (const InstanceBatch& draw : draws) {
                device.SetVertexBuffer(draw.mesh->GetVertexBuffer());
                device.SetIndexBuffer(draw.mesh->GetIndexBuffer(), Mesh::GetIndexType());
                device.SetFrameInstances(instances, draw.firstInstance);
                bind(draw);
                device.DrawIndexedInstanced(draw.mesh->IndexCount(), 0, 0, draw.instanceCount);
            }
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
        return MakeInstanced(MakeLitPipelineDesc(), ShaderIds::lit3DInstanced);
    }

    PipelineDesc Renderer3D::MakeInstancedShadowedLitPipelineDesc() {
        return MakeInstanced(MakeShadowedLitPipelineDesc(), ShaderIds::lit3DShadowedInstanced);
    }

    PipelineDesc Renderer3D::MakeInstancedShadowDepthPipelineDesc() {
        return MakeInstanced(MakeShadowDepthPipelineDesc(), ShaderIds::shadowDepth3DInstanced);
    }

    PipelineDesc Renderer3D::MakeInstancedSurfaceLitPipelineDesc() {
        return MakeInstanced(MakeLitPipelineDesc(), ShaderIds::lit3DSurfaceInstanced);
    }

    PipelineDesc Renderer3D::MakeInstancedSurfaceShadowedLitPipelineDesc() {
        return MakeInstanced(MakeShadowedLitPipelineDesc(), ShaderIds::lit3DSurfaceShadowedInstanced);
    }

    Mat4 Renderer3D::LightViewProjection(const DirectionalLight& light, const DirectionalShadow& shadow) {
        const Vec3 direction = light.direction.Normalized();
        const Vec3 up = std::abs(direction.y) < kSteepLightY ? kWorldUp : kSteepLightUp;
        const float radius = shadow.radius;
        const Mat4 view = Mat4::LookAt(shadow.center - direction * radius, shadow.center, up);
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

    DrawConstants Renderer3D::MakeDrawConstants(const MeshInstance& instance) {
        return DrawConstants{instance.model, ColorToLinear(instance.material.tint)};
    }

    void Renderer3D::Reset() {
        _white = {};
        _shadowMap = {};
        _depth = {};
        _shadowDepthPipeline = {};
        _shadowedPipeline = {};
        _pipeline = {};
        _device = {};
    }

    std::expected<void, String> Renderer3D::Prepare(IRenderer& renderer, IGpuDevice& device, uint32_t width, uint32_t height) {
        if (_device.Get() != &device) {
            Reset();
            _device = IntrusivePtr<IGpuDevice>(&device);
        }
        if (!_depth || _depth->GetWidth() != width || _depth->GetHeight() != height) {
            _depth = device.CreateDepthTexture(width, height);
            if (!_depth) {
                return std::unexpected(Format("Renderer3D: no depth texture of {} x {}", width, height));
            }
        }
        if (!_white) {
            const Array<uint8_t, kWhitePixelBytes> pixel = {kWhiteByte, kWhiteByte, kWhiteByte, kWhiteByte};
            _white = renderer.CreateTexture(pixel.data(), 1, 1);
            if (!_white) {
                return std::unexpected(String("Renderer3D: no white texture"));
            }
        }
        return {};
    }

    std::expected<void, String> Renderer3D::PrepareShadow(IGpuDevice& device, uint32_t resolution) {
        if (std::expected<void, String> made = EnsurePipeline(device, MakeInstancedShadowDepthPipelineDesc(), _shadowDepthPipeline); !made) {
            return made;
        }
        if (std::expected<void, String> made = EnsurePipeline(device, MakeInstancedShadowedLitPipelineDesc(), _shadowedPipeline); !made) {
            return made;
        }
        if (!_shadowMap || _shadowMap->GetWidth() != resolution) {
            _shadowMap = device.CreateDepthTexture(resolution, resolution);
            if (!_shadowMap) {
                return std::unexpected(Format("Renderer3D: no shadow map of {} x {}", resolution, resolution));
            }
        }
        return {};
    }

    void Renderer3D::DrawShadowMap(IGpuDevice& device, const GpuFrameInstances& instances, const Mat4& lightViewProjection) {
        PassDesc pass;
        pass.colorAttachment = false;
        pass.depth = PassDepth{_shadowMap.Get(), PassLoadOp::Clear, 1.0f};
        pass.debugName = ShaderIds::shadowDepth3D;
        device.BeginPass(pass);
        device.SetPipeline(*_shadowDepthPipeline);
        const ShadowPassConstants frame{lightViewProjection};
        device.SetConstants(ConstantsSlot::Frame, BytesOf(frame));
        DrawBatches(device, instances, _batches.ShadowDraws(), [](const InstanceBatch&) {});
        device.EndPass();
    }

    std::expected<void, String> Renderer3D::Render(IRenderer& renderer, const Scene3D& scene, const PassDesc& base) {
        if (std::none_of(scene.instances.begin(), scene.instances.end(), [](const MeshInstance& instance) { return instance.mesh != nullptr; })) {
            return {};
        }
        const Optional<DirectionalShadow>& shadow = scene.light.shadow;
        if (shadow) {
            if (std::expected<void, String> checked = CheckShadow(scene.light, *shadow); !checked) {
                return checked;
            }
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
        if (std::expected<void, String> prepared = Prepare(renderer, gpu, static_cast<uint32_t>(width), static_cast<uint32_t>(height)); !prepared) {
            return prepared;
        }
        // Everything is made before the first pass, so that a failure records nothing
        std::expected<void, String> made = shadow ? PrepareShadow(gpu, shadow->resolution) : EnsurePipeline(gpu, MakeInstancedLitPipelineDesc(), _pipeline);
        if (!made) {
            return made;
        }

        _batches.Build({scene.instances.data(), scene.instances.size()});
        const Span<const InstanceData> data = _batches.Instances();
        const GpuFrameInstances instances = gpu.AddFrameInstances({reinterpret_cast<const std::byte*>(data.data()), data.size() * sizeof(InstanceData)}, sizeof(InstanceData));

        ShadowedFrameConstants frame;
        frame.lit = MakeFrameConstants(scene, width / height);
        if (shadow) {
            frame.lightViewProjection = LightViewProjection(scene.light, *shadow);
            frame.shadowParams = Vec4(1.0f / static_cast<float>(shadow->resolution), shadow->bias / (2.0f * shadow->radius), 0.0f, 0.0f);
            DrawShadowMap(gpu, instances, frame.lightViewProjection);
        }

        PassDesc pass = base;
        pass.depth = PassDepth{_depth.Get(), PassLoadOp::Clear, 1.0f};
        gpu.BeginPass(pass);
        gpu.SetPipeline(shadow ? *_shadowedPipeline : *_pipeline);
        gpu.SetConstants(ConstantsSlot::Frame, shadow ? BytesOf(frame) : BytesOf(frame.lit));
        if (shadow) {
            gpu.SetDepthTexture(kShadowTextureSlot, *_shadowMap);
        }
        DrawBatches(gpu, instances, _batches.LitDraws(), [this, &gpu](const InstanceBatch& draw) { gpu.SetTexture(kLitTextureSlot, draw.texture != nullptr ? *draw.texture : *_white); });
        gpu.EndPass();
        return {};
    }

}  // namespace BECore
