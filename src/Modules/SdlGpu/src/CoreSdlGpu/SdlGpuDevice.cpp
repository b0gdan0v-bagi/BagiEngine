#include "SdlGpuDevice.h"

#include <BECore/Logger/LogEvent.h>
#include <BECore/Memory/MemTag.h>
#include <BECore/Renderer/Gpu/GpuValidation.h>
#include <CoreSdlGpu/SdlGpuFormats.h>
#include <CoreSdlGpu/SdlGpuRenderTarget.h>
#include <CoreSdlGpu/SdlGpuRendererBackend.h>
#include <SDL3/SDL_gpu.h>

namespace BECore {

    namespace {

        constexpr uint32_t kIndicesPerTriangle = 3;
        constexpr uint32_t kFirstSamplerSlot = 0;
        // SDL clamps the level of detail to this, so it only has to be past the longest chain
        constexpr float kEveryMipLevel = 1000.0f;

        SDL_GPULoadOp ToSdlLoadOp(PassLoadOp loadOp) {
            switch (loadOp) {
                case PassLoadOp::Clear:
                    return SDL_GPU_LOADOP_CLEAR;
                case PassLoadOp::Load:
                    return SDL_GPU_LOADOP_LOAD;
                case PassLoadOp::DontCare:
                    return SDL_GPU_LOADOP_DONT_CARE;
            }
            return SDL_GPU_LOADOP_CLEAR;
        }

        SDL_GPUSamplerAddressMode ToSdlAddressMode(TextureWrap wrap) {
            switch (wrap) {
                case TextureWrap::Clamp:
                    return SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
                case TextureWrap::Repeat:
                    return SDL_GPU_SAMPLERADDRESSMODE_REPEAT;
                case TextureWrap::Mirror:
                    return SDL_GPU_SAMPLERADDRESSMODE_MIRRORED_REPEAT;
            }
            return SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
        }

        // Trilinear, as the textures of the Vulkan backend are sampled
        SDL_GPUSampler* CreateTextureSampler(SDL_GPUDevice& device, const TextureSampling& sampling) {
            SDL_GPUSamplerCreateInfo info{};
            info.min_filter = SDL_GPU_FILTER_LINEAR;
            info.mag_filter = SDL_GPU_FILTER_LINEAR;
            info.mipmap_mode = SDL_GPU_SAMPLERMIPMAPMODE_LINEAR;
            info.address_mode_u = ToSdlAddressMode(sampling.wrap.u);
            info.address_mode_v = ToSdlAddressMode(sampling.wrap.v);
            info.address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
            info.max_lod = kEveryMipLevel;
            info.enable_anisotropy = sampling.anisotropy > 1;
            info.max_anisotropy = static_cast<float>(sampling.anisotropy);
            return SDL_CreateGPUSampler(&device, &info);
        }

        // Nearest and without a comparison: the shader reads the stored depth and filters and compares itself
        SDL_GPUSampler* CreateDepthSampler(SDL_GPUDevice& device) {
            SDL_GPUSamplerCreateInfo info{};
            info.min_filter = SDL_GPU_FILTER_NEAREST;
            info.mag_filter = SDL_GPU_FILTER_NEAREST;
            info.mipmap_mode = SDL_GPU_SAMPLERMIPMAPMODE_NEAREST;
            info.address_mode_u = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
            info.address_mode_v = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
            info.address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
            return SDL_CreateGPUSampler(&device, &info);
        }

        void ReleaseSampler(SDL_GPUDevice* device, SDL_GPUSampler*& sampler) {
            if (sampler) {
                SDL_ReleaseGPUSampler(device, sampler);
                sampler = nullptr;
            }
        }

    }  // namespace

    bool SdlGpuDevice::Initialize(SdlGpuRendererBackend& backend, SDL_GPUDevice& device, SdlGpuDriver driver, SdlGpuObjects& objects) {
        _textureSamplers.front() = CreateTextureSampler(device, TextureSampling{});
        _depthSampler = _textureSamplers.front() ? CreateDepthSampler(device) : nullptr;
        if (!_depthSampler) {
            LOG_ERROR("SdlGpuDevice: cannot make the samplers: {}", SDL_GetError());
            ReleaseSampler(&device, _textureSamplers.front());
            return false;
        }
        _frameGeometry.Initialize(device);
        _backend = &backend;
        _device = &device;
        _driver = driver;
        _objects = &objects;
        return true;
    }

    void SdlGpuDevice::Destroy() {
        // A command buffer with an open pass can be neither submitted nor cancelled
        if (_pass == SdlGpuPassState::Recording) {
            SDL_EndGPURenderPass(_renderPass);
        }
        _pass = SdlGpuPassState::Closed;
        _bound = {};
        _instanceBlocks.clear();
        _storageBlocks.clear();
        _frameGeometry.Destroy();
        for (SDL_GPUSampler*& sampler : _textureSamplers) {
            ReleaseSampler(_device, sampler);
        }
        ReleaseSampler(_device, _depthSampler);
        _backend = nullptr;
        _device = nullptr;
        _objects = nullptr;
    }

    void SdlGpuDevice::BeginFrame() {
        _pass = SdlGpuPassState::Closed;
        _bound = {};
        _frameGeometry.BeginFrame();
        _instanceBlocks.clear();
        _storageBlocks.clear();
        ++_frame;
    }

    void SdlGpuDevice::ClosePassAtPresent() {
        if (_pass == SdlGpuPassState::Recording) {
            Report(SdlGpuFault::PassOrder, "Present() found a pass still open (BeginPass() without EndPass()), it is ended");
            EndPass();
        }
        _pass = SdlGpuPassState::Closed;
    }

    void SdlGpuDevice::RecordInto2DPass(PassKey<SdlGpuRendererBackend>, SDL_GPUCommandBuffer& commands, SDL_GPURenderPass& renderPass, uint32_t width, uint32_t height, bool newPass,
                                        FunctionRef<void()> record) {
        ASSERT(_backend != nullptr && _pass == SdlGpuPassState::Closed);
        _pass = SdlGpuPassState::In2DPass;
        _commands = &commands;
        _renderPass = &renderPass;
        _targetWidth = width;
        _targetHeight = height;
        _passHasColor = true;
        _passColorFormat = ColorFormat::Output;
        _passTarget = nullptr;
        _passDepth = nullptr;
        if (newPass) {
            // SDL has begun the pass with the viewport and the scissor of the whole target
            _viewportEmpty = false;
            _scissorEmpty = false;
            _bound = {};
        }
        record();
        _pass = SdlGpuPassState::Closed;
    }

    IntrusivePtr<IGpuBuffer> SdlGpuDevice::CreateBuffer(const BufferDesc& desc, Span<const std::byte> initial) {
        if (!_backend) {
            return {};
        }
        return SdlGpuBuffer::Create(*_device, *_objects, desc, initial);
    }

    std::expected<IntrusivePtr<IGpuPipeline>, String> SdlGpuDevice::CreatePipeline(const PipelineDesc& desc) {
        if (!_backend) {
            return std::unexpected(String("SDL GPU: the backend of the device is destroyed"));
        }
        // SDL asserts on a colour format its device does not draw into
        if (desc.colorAttachment && !SupportsColorFormat(desc.colorFormat)) {
            return std::unexpected(
                Format("SDL GPU: pipeline '{}' has the color format {}, which this device does not draw into", desc.debugName.ToStringView(), EnumUtils<ColorFormat>::ToString(desc.colorFormat)));
        }
        std::expected<IntrusivePtr<SdlGpuPipeline>, String> pipeline = SdlGpuPipeline::Create(*_device, _driver, *_objects, desc);
        if (!pipeline) {
            return std::unexpected(std::move(pipeline.error()));
        }
        return IntrusivePtr<IGpuPipeline>(std::move(*pipeline));
    }

    IntrusivePtr<IGpuDepthTexture> SdlGpuDevice::CreateDepthTexture(uint32_t width, uint32_t height) {
        if (!_backend) {
            return {};
        }
        return SdlGpuDepthTexture::Create(*_device, *_objects, width, height);
    }

    void SdlGpuDevice::Report(SdlGpuFault fault, StringView reason) {
        const uint32_t bit = 1u << +fault;
        if ((_reportedFaults & bit) == 0) {
            _reportedFaults |= bit;
            LOG_ERROR("SdlGpuDevice: {}; the call is dropped (said once for this kind of fault)", reason);
        }
    }

    bool SdlGpuDevice::RequirePass(StringView call) {
        if (_backend != nullptr && _pass == SdlGpuPassState::Closed) {
            Report(SdlGpuFault::PassOrder, Format("{} outside a pass", call));
        }
        return _pass == SdlGpuPassState::Recording || _pass == SdlGpuPassState::In2DPass;
    }

    bool SdlGpuDevice::SupportsColorFormat(ColorFormat format) const {
        if (format == ColorFormat::Output) {
            return true;
        }
        return _device != nullptr && SDL_GPUTextureSupportsFormat(_device, ToSdlGpuColorFormat(format), SDL_GPU_TEXTURETYPE_2D, SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER);
    }

    void SdlGpuDevice::BeginPass(const PassDesc& desc) {
        BE_PROFILE_SCOPE("SdlGpuDevice::BeginPass");
        if (_backend == nullptr) {
            return;
        }
        if (_pass != SdlGpuPassState::Closed) {
            if (_pass == SdlGpuPassState::Recording) {
                Report(SdlGpuFault::PassOrder, "BeginPass inside a pass");
            }
            return;
        }
        _backend->Flush();  // the 2D quads gathered before the pass are drawn before it
        _backend->EndDrawPass({});
        SDL_GPUCommandBuffer* commands = _backend->GetFrameCommands({});
        if (!commands) {
            _pass = SdlGpuPassState::Skipped;
            return;
        }
        if (const GpuValidation valid = ValidatePassDesc(desc); !valid) {
            Report(SdlGpuFault::Pass, valid.error());
            return;
        }
        // Stays without a texture and a size in a depth-only pass
        SdlGpuColorTarget target;
        if (desc.colorAttachment) {
            const std::expected<SdlGpuColorTarget, StringView> found = _backend->FindGpuColorTarget({}, desc);
            if (!found) {
                Report(SdlGpuFault::Pass, found.error());
                return;
            }
            target = *found;
        }

        SdlGpuDepthTexture* depth = nullptr;
        SDL_GPUDepthStencilTargetInfo depthInfo{};
        if (desc.depth) {
            depth = dynamic_cast<SdlGpuDepthTexture*>(desc.depth->texture);
            if (depth == nullptr || !depth->IsOwnedBy(*_objects)) {
                Report(SdlGpuFault::Pass, "the depth texture of the pass is not one of this device");
                return;
            }
            if (!desc.colorAttachment) {
                target.width = depth->GetWidth();
                target.height = depth->GetHeight();
            } else if (const GpuValidation fits = ValidateDepthSize(depth->GetWidth(), depth->GetHeight(), target.width, target.height); !fits) {
                Report(SdlGpuFault::Pass, fits.error());
                return;
            }
            // A texture nothing has written has no content to load
            const bool loadsNothing = desc.depth->loadOp == PassLoadOp::Load && !depth->IsWritten();
            depthInfo.texture = depth->GetSdlTexture();
            depthInfo.clear_depth = desc.depth->clearValue;
            depthInfo.load_op = ToSdlLoadOp(loadsNothing ? PassLoadOp::Clear : desc.depth->loadOp);
            depthInfo.store_op = SDL_GPU_STOREOP_STORE;
            depthInfo.stencil_load_op = SDL_GPU_LOADOP_DONT_CARE;
            depthInfo.stencil_store_op = SDL_GPU_STOREOP_DONT_CARE;
        }

        SDL_GPUColorTargetInfo colorInfo{};
        colorInfo.texture = target.texture;
        colorInfo.clear_color = SDL_FColor{target.clearColor.x, target.clearColor.y, target.clearColor.z, target.clearColor.w};
        colorInfo.load_op = ToSdlLoadOp(target.loadOp);
        colorInfo.store_op = SDL_GPU_STOREOP_STORE;

        SDL_GPURenderPass* renderPass = nullptr;
        {
            BE_MEM_TAG(Driver);
            renderPass = SDL_BeginGPURenderPass(commands, desc.colorAttachment ? &colorInfo : nullptr, desc.colorAttachment ? 1 : 0, depth != nullptr ? &depthInfo : nullptr);
        }
        if (!renderPass) {
            LOG_ERROR("SdlGpuDevice: cannot begin a pass: {}", SDL_GetError());
            return;
        }
        if (desc.colorAttachment) {
            _backend->MarkColorWritten({}, target.renderTarget);
        }
        if (depth != nullptr) {
            depth->MarkWritten();
        }
        _pass = SdlGpuPassState::Recording;
        _commands = commands;
        _renderPass = renderPass;
        _targetWidth = target.width;
        _targetHeight = target.height;
        _passHasColor = desc.colorAttachment;
        _passColorFormat = target.renderTarget ? target.renderTarget->GetColorFormat() : ColorFormat::Output;
        _passTarget = target.renderTarget;
        _passDepth = depth;
        // SDL starts a pass with the viewport and the scissor of the whole target
        _viewportEmpty = false;
        _scissorEmpty = false;
        _bound = {};
    }

    void SdlGpuDevice::EndPass() {
        if (_pass == SdlGpuPassState::Skipped) {
            _pass = SdlGpuPassState::Closed;
            return;
        }
        if (!RequirePass("EndPass")) {
            return;
        }
        SDL_EndGPURenderPass(_renderPass);
        _pass = SdlGpuPassState::Closed;
        _bound = {};
    }

    void SdlGpuDevice::SetPipeline(IGpuPipeline& pipeline) {
        if (!RequirePass("SetPipeline")) {
            return;
        }
        auto* sdlPipeline = dynamic_cast<SdlGpuPipeline*>(&pipeline);
        if (sdlPipeline == nullptr || !sdlPipeline->IsOwnedBy(*_objects)) {
            Report(SdlGpuFault::Pipeline, "the pipeline is not one of this device");
            return;
        }
        if (const GpuValidation fits = ValidatePipelineInPass(sdlPipeline->GetDesc(), _passHasColor, _passDepth != nullptr, _passColorFormat); !fits) {
            Report(SdlGpuFault::Pipeline, fits.error());
            return;
        }
        SDL_BindGPUGraphicsPipeline(_renderPass, sdlPipeline->GetSdlPipeline());
        _bound.pipeline = IntrusivePtr<SdlGpuPipeline>(sdlPipeline);
        _bound.constantsSet = {};  // SDL keeps what was pushed, the contract does not
        _bound.staleStorage = true;
        _bound.staleTextures = true;
    }

    void SdlGpuDevice::SetVertexBuffer(IGpuBuffer& buffer) {
        if (!RequirePass("SetVertexBuffer")) {
            return;
        }
        const auto* sdlBuffer = dynamic_cast<const SdlGpuBuffer*>(&buffer);
        if (sdlBuffer == nullptr || !sdlBuffer->IsOwnedBy(*_objects) || buffer.GetDesc().usage != BufferUsage::Vertex) {
            Report(SdlGpuFault::Buffer, "SetVertexBuffer got no vertex buffer of this device");
            return;
        }
        BindVertices(sdlBuffer->GetSdlBuffer(), 0);
        _bound.heldVertexBuffer = IntrusivePtr<IGpuBuffer>(&buffer);
    }

    void SdlGpuDevice::SetIndexBuffer(IGpuBuffer& buffer, IndexType type) {
        if (!RequirePass("SetIndexBuffer")) {
            return;
        }
        const auto* sdlBuffer = dynamic_cast<const SdlGpuBuffer*>(&buffer);
        if (sdlBuffer == nullptr || !sdlBuffer->IsOwnedBy(*_objects) || buffer.GetDesc().usage != BufferUsage::Index) {
            Report(SdlGpuFault::Buffer, "SetIndexBuffer got no index buffer of this device");
            return;
        }
        const SDL_GPUBufferBinding binding{sdlBuffer->GetSdlBuffer(), 0};
        SDL_BindGPUIndexBuffer(_renderPass, &binding, type == IndexType::Uint16 ? SDL_GPU_INDEXELEMENTSIZE_16BIT : SDL_GPU_INDEXELEMENTSIZE_32BIT);
        _bound.indexCapacity = buffer.GetDesc().size / IndexTypeSize(type);
    }

    void SdlGpuDevice::SetFrameGeometry(Span<const std::byte> vertices, Span<const uint32_t> indices) {
        if (!RequirePass("SetFrameGeometry")) {
            return;
        }
        if (const GpuValidation valid = ValidateFrameGeometry(vertices.size(), indices.size()); !valid) {
            Report(SdlGpuFault::Buffer, valid.error());
            return;
        }
        const Span<const std::byte> indexBytes{reinterpret_cast<const std::byte*>(indices.data()), indices.size_bytes()};
        const Optional<SdlGpuFrameGeometry::Range> range = _frameGeometry.Add(vertices, indexBytes);
        if (!range) {
            // Logged. A draw that follows is dropped, not made of the geometry bound before
            _bound.vertexBuffer = nullptr;
            _bound.heldVertexBuffer = {};
            _bound.indexCapacity = 0;
            return;
        }
        BindVertices(range->vertices, range->vertexOffset);
        const SDL_GPUBufferBinding indexBinding{range->indices, range->indexOffset};
        SDL_BindGPUIndexBuffer(_renderPass, &indexBinding, SDL_GPU_INDEXELEMENTSIZE_32BIT);
        _bound.indexCapacity = static_cast<uint32_t>(indices.size());
        _backend->CountGpuUpload({}, vertices.size() + indexBytes.size());
    }

    GpuFrameInstances SdlGpuDevice::AddFrameInstances(Span<const std::byte> bytes, uint32_t stride) {
        if (_backend == nullptr || _backend->GetFrameCommands({}) == nullptr) {
            return {};
        }
        if (const GpuValidation valid = ValidateFrameInstances(bytes.size(), stride); !valid) {
            Report(SdlGpuFault::Buffer, valid.error());
            return {};
        }
        const Optional<SdlGpuFrameGeometry::InstanceRange> range = _frameGeometry.AddInstances(bytes);
        if (!range) {
            return {};  // logged
        }
        const GpuFrameInstances handle{static_cast<uint32_t>(bytes.size() / stride), stride, static_cast<uint32_t>(_instanceBlocks.size()), _frame};
        _instanceBlocks.push_back({handle, *range});
        _backend->CountGpuUpload({}, bytes.size());
        return handle;
    }

    void SdlGpuDevice::SetFrameInstances(const GpuFrameInstances& instances, uint32_t firstInstance) {
        if (!RequirePass("SetFrameInstances")) {
            return;
        }
        if (instances.Empty()) {
            _bound.instances = {};
            _bound.staleInstances = false;
            return;
        }
        if (instances.index >= _instanceBlocks.size() || _instanceBlocks[instances.index].handle != instances) {
            Report(SdlGpuFault::Buffer, "SetFrameInstances got a block this frame did not add");
            return;
        }
        if (const GpuValidation inside = ValidateFirstInstance(firstInstance, instances.count); !inside) {
            Report(SdlGpuFault::Buffer, inside.error());
            return;
        }
        const SdlGpuFrameGeometry::InstanceRange& range = _instanceBlocks[instances.index].range;
        _bound.instances = instances;
        _bound.firstInstance = firstInstance;
        _bound.instanceBuffer = range.buffer;
        _bound.instanceOffset = range.offset + firstInstance * instances.stride;
        _bound.heldInstanceBuffer = {};
        _bound.staleInstances = true;
    }

    void SdlGpuDevice::SetInstanceBuffer(IGpuBuffer& buffer, uint32_t stride, uint32_t firstInstance) {
        if (!RequirePass("SetInstanceBuffer")) {
            return;
        }
        const auto* sdlBuffer = dynamic_cast<const SdlGpuBuffer*>(&buffer);
        if (sdlBuffer == nullptr || !sdlBuffer->IsOwnedBy(*_objects)) {
            Report(SdlGpuFault::Buffer, "SetInstanceBuffer got no vertex buffer of this device");
            return;
        }
        if (const GpuValidation valid = ValidateInstanceBuffer(buffer.GetDesc(), stride, firstInstance); !valid) {
            Report(SdlGpuFault::Buffer, valid.error());
            return;
        }
        _bound.instances = {buffer.GetDesc().size / stride, stride};
        _bound.firstInstance = firstInstance;
        _bound.instanceBuffer = sdlBuffer->GetSdlBuffer();
        _bound.instanceOffset = firstInstance * stride;
        _bound.heldInstanceBuffer = IntrusivePtr<IGpuBuffer>(&buffer);
        _bound.staleInstances = true;
    }

    GpuFrameStorage SdlGpuDevice::AddFrameStorage(Span<const std::byte> bytes, uint32_t stride) {
        if (_backend == nullptr || _backend->GetFrameCommands({}) == nullptr) {
            return {};
        }
        if (const GpuValidation valid = ValidateFrameStorage(bytes.size(), stride); !valid) {
            Report(SdlGpuFault::Buffer, valid.error());
            return {};
        }
        SDL_GPUBuffer* buffer = _frameGeometry.AddStorage(bytes);
        if (buffer == nullptr) {
            return {};  // logged
        }
        const GpuFrameStorage handle{static_cast<uint32_t>(bytes.size() / stride), stride, static_cast<uint32_t>(_storageBlocks.size()), _frame};
        _storageBlocks.push_back({handle, buffer});
        _backend->CountGpuUpload({}, bytes.size());
        return handle;
    }

    void SdlGpuDevice::SetFrameStorage(const GpuFrameStorage& storage) {
        if (!RequirePass("SetFrameStorage")) {
            return;
        }
        if (!storage.Empty() && (storage.index >= _storageBlocks.size() || _storageBlocks[storage.index].handle != storage)) {
            Report(SdlGpuFault::Buffer, "SetFrameStorage got a block this frame did not add");
            return;
        }
        _bound.storage = storage;
        _bound.storageBuffer = storage.Empty() ? nullptr : _storageBlocks[storage.index].buffer;
        _bound.staleStorage = true;
    }

    void SdlGpuDevice::BindStorage() {
        if (!_bound.staleStorage || _bound.pipeline->GetDesc().storageStride == 0) {
            return;
        }
        SDL_BindGPUVertexStorageBuffers(_renderPass, 0, &_bound.storageBuffer, 1);
        _bound.staleStorage = false;
    }

    void SdlGpuDevice::BindVertices(SDL_GPUBuffer* buffer, uint32_t offset) {
        const SDL_GPUBufferBinding binding{buffer, offset};
        SDL_BindGPUVertexBuffers(_renderPass, kSdlGpuVertexSlot, &binding, 1);
        _bound.vertexBuffer = buffer;
        _bound.heldVertexBuffer = {};
        _bound.vertexOffset = offset;
    }

    void SdlGpuDevice::BindInstances() {
        if (!_bound.staleInstances) {
            return;
        }
        // One call from the vertex slot on: the vendored SDL's Metal driver binds the wrong buffer in a call that starts at a later slot
        static_assert(kSdlGpuInstanceSlot == kSdlGpuVertexSlot + 1);
        const Array<SDL_GPUBufferBinding, 2> bindings{{{_bound.vertexBuffer, _bound.vertexOffset}, {_bound.instanceBuffer, _bound.instanceOffset}}};
        SDL_BindGPUVertexBuffers(_renderPass, kSdlGpuVertexSlot, bindings.data(), static_cast<Uint32>(bindings.size()));
        _bound.staleInstances = false;
    }

    SDL_GPUSampler* SdlGpuDevice::FindTextureSampler(const TextureSampling& sampling) {
        const uint32_t level = ClampAnisotropy(sampling.anisotropy, GetMaxAnisotropy());
        const size_t index = ((level - 1) * kWrapCount + static_cast<size_t>(sampling.wrap.u)) * kWrapCount + static_cast<size_t>(sampling.wrap.v);
        SDL_GPUSampler*& sampler = _textureSamplers[index];
        if (!sampler) {
            sampler = CreateTextureSampler(*_device, {sampling.wrap, level});
        }
        return sampler;
    }

    void SdlGpuDevice::SetTexture(uint32_t slot, ITexture& texture, const TextureSampling& sampling) {
        if (!RequirePass("SetTexture")) {
            return;
        }
        if (!CheckSlot(slot)) {
            return;
        }
        auto* sdlTexture = dynamic_cast<SdlGpuTexture*>(&texture);
        if (sdlTexture == nullptr || !sdlTexture->IsOwnedBy(*_objects)) {
            Report(SdlGpuFault::Texture, "SetTexture got no loaded texture of this backend");
            return;
        }
        SDL_GPUSampler* sampler = FindTextureSampler(sampling);
        if (sampler == nullptr) {
            Report(SdlGpuFault::Texture, SDL_GetError());
            sampler = _textureSamplers.front();
        }
        _bound.samplers[slot] = sampler;
        _bound.textures[slot] = IntrusivePtr<SdlGpuTexture>(sdlTexture);
        _bound.depthTextures[slot] = {};
        _bound.targetTextures[slot] = {};
        _bound.staleTextures = true;
    }

    void SdlGpuDevice::SetDepthTexture(uint32_t slot, IGpuDepthTexture& texture) {
        if (!RequirePass("SetDepthTexture") || !CheckSlot(slot)) {
            return;
        }
        auto* depth = dynamic_cast<SdlGpuDepthTexture*>(&texture);
        if (depth == nullptr || !depth->IsOwnedBy(*_objects)) {
            Report(SdlGpuFault::Texture, "SetDepthTexture got no depth texture of this device");
            return;
        }
        if (_passDepth == depth) {
            Report(SdlGpuFault::Texture, "SetDepthTexture got the depth attachment of the open pass");
            return;
        }
        if (!depth->IsWritten()) {
            Report(SdlGpuFault::Texture, "SetDepthTexture got a depth texture no earlier pass has written");
            return;
        }
        _bound.depthTextures[slot] = IntrusivePtr<SdlGpuDepthTexture>(depth);
        _bound.textures[slot] = {};
        _bound.targetTextures[slot] = {};
        _bound.staleTextures = true;
    }

    void SdlGpuDevice::SetTargetTexture(uint32_t slot, IRenderTarget& target) {
        if (!RequirePass("SetTargetTexture")) {
            return;
        }
        auto* sdlTarget = dynamic_cast<SdlGpuRenderTarget*>(&target);
        if (sdlTarget == nullptr || !sdlTarget->IsOwnedBy(*_objects) || sdlTarget->GetSdlTexture() == nullptr) {
            Report(SdlGpuFault::Texture, "SetTargetTexture got no render target of this device");
            return;
        }
        if (const GpuValidation valid = ValidateTargetTexture(slot, _passTarget == sdlTarget, sdlTarget->IsWritten()); !valid) {
            Report(SdlGpuFault::Texture, valid.error());
            return;
        }
        _bound.targetTextures[slot] = IntrusivePtr<SdlGpuRenderTarget>(sdlTarget);
        _bound.textures[slot] = {};
        _bound.depthTextures[slot] = {};
        _bound.staleTextures = true;
    }

    void SdlGpuDevice::SetConstants(ConstantsSlot slot, Span<const std::byte> bytes) {
        if (!RequirePass("SetConstants")) {
            return;
        }
        if (!_bound.pipeline) {
            Report(SdlGpuFault::Constants, "SetConstants without a pipeline");
            return;
        }
        if (const GpuValidation valid = ValidateConstants(_bound.pipeline->GetDesc(), slot, bytes.size()); !valid) {
            Report(SdlGpuFault::Constants, valid.error());
            return;
        }
        if (bytes.empty()) {
            return;  // the pipeline declares no such block
        }
        // A block is read by both stages, and SDL keeps a slot per stage
        const auto size = static_cast<Uint32>(bytes.size());
        SDL_PushGPUVertexUniformData(_commands, +slot, bytes.data(), size);
        SDL_PushGPUFragmentUniformData(_commands, +slot, bytes.data(), size);
        _bound.constantsSet[+slot] = true;
    }

    void SdlGpuDevice::SetViewport(const Rect& rect) {
        if (!RequirePass("SetViewport")) {
            return;
        }
        const Optional<Rect> inside = ViewportInTarget(rect, _targetWidth, _targetHeight);
        _viewportEmpty = !inside;
        if (!inside) {
            return;
        }
        const SDL_GPUViewport viewport{inside->x, inside->y, inside->w, inside->h, 0.0f, 1.0f};
        SDL_SetGPUViewport(_renderPass, &viewport);
    }

    void SdlGpuDevice::SetScissor(const Rect& rect) {
        if (!RequirePass("SetScissor")) {
            return;
        }
        // A scissor without a pixel is not handed to SDL: the draws are dropped instead
        const Optional<GpuPixelRect> inside = ScissorInTarget(rect, _targetWidth, _targetHeight);
        _scissorEmpty = !inside;
        if (!inside) {
            return;
        }
        const SDL_Rect scissor{static_cast<int>(inside->x), static_cast<int>(inside->y), static_cast<int>(inside->width), static_cast<int>(inside->height)};
        SDL_SetGPUScissor(_renderPass, &scissor);
    }

    bool SdlGpuDevice::CheckSlot(uint32_t slot) {
        if (slot >= kMaxTextureSlots) {
            Report(SdlGpuFault::Texture, Format("texture slot {} is past the {} slots", slot, kMaxTextureSlots));
            return false;
        }
        return true;
    }

    bool SdlGpuDevice::HasAllInputs() {
        if (const GpuValidation set = ValidateConstantsSet(_bound.pipeline->GetDesc(), _bound.constantsSet); !set) {
            Report(SdlGpuFault::Draw, set.error());
            return false;
        }
        if (const GpuValidation storage = ValidateStorageDraw(_bound.pipeline->GetDesc(), _bound.storage); !storage) {
            Report(SdlGpuFault::Draw, storage.error());
            return false;
        }
        for (uint32_t slot = 0; slot < _bound.pipeline->GetTextureSlotCount(); ++slot) {
            if (!_bound.textures[slot] && !_bound.depthTextures[slot] && !_bound.targetTextures[slot]) {
                Report(SdlGpuFault::Draw, Format("DrawIndexed without a texture in slot {}, which the shader reads", slot));
                return false;
            }
        }
        return true;
    }

    void SdlGpuDevice::BindTextures() {
        const uint32_t count = _bound.pipeline->GetTextureSlotCount();
        if (!_bound.staleTextures || count == 0) {
            return;
        }
        Array<SDL_GPUTextureSamplerBinding, kMaxTextureSlots> bindings{};
        for (uint32_t slot = 0; slot < count; ++slot) {
            if (_bound.textures[slot]) {
                bindings[slot] = {_bound.textures[slot]->GetSdlTexture(), _bound.samplers[slot]};
            } else if (_bound.targetTextures[slot]) {
                // One level, so the trilinear sampler of the textures filters it linearly
                bindings[slot] = {_bound.targetTextures[slot]->GetSdlTexture(), _textureSamplers.front()};
            } else {
                bindings[slot] = {_bound.depthTextures[slot]->GetSdlTexture(), _depthSampler};
            }
        }
        SDL_BindGPUFragmentSamplers(_renderPass, kFirstSamplerSlot, bindings.data(), count);
        _bound.staleTextures = false;
    }

    void SdlGpuDevice::DrawIndexedInstanced(uint32_t indexCount, uint32_t firstIndex, int32_t vertexOffset, uint32_t instanceCount) {
        if (!RequirePass("DrawIndexed")) {
            return;
        }
        if (!_bound.pipeline) {
            Report(SdlGpuFault::Draw, "DrawIndexed without a pipeline");
            return;
        }
        if (_bound.vertexBuffer == nullptr || _bound.indexCapacity == 0) {
            Report(SdlGpuFault::Draw, "DrawIndexed without a vertex buffer and an index buffer");
            return;
        }
        if (!HasAllInputs()) {
            return;
        }
        if (const GpuValidation inside = ValidateIndexRange(indexCount, firstIndex, _bound.indexCapacity); !inside) {
            Report(SdlGpuFault::Draw, inside.error());
            return;
        }
        if (const GpuValidation fits = ValidateInstancedDraw(_bound.pipeline->GetDesc(), _bound.instances, _bound.firstInstance, instanceCount); !fits) {
            Report(SdlGpuFault::Draw, fits.error());
            return;
        }
        if (indexCount == 0 || instanceCount == 0 || _viewportEmpty || _scissorEmpty) {
            return;
        }
        BindInstances();
        BindStorage();
        BindTextures();
        SDL_DrawGPUIndexedPrimitives(_renderPass, indexCount, instanceCount, firstIndex, vertexOffset, 0);
        if (_pass == SdlGpuPassState::Recording) {
            const ITexture* texture = _bound.pipeline->GetTextureSlotCount() > 0 ? _bound.textures[0].Get() : nullptr;
            _backend->CountGpuDraw({}, texture, indexCount / kIndicesPerTriangle, instanceCount);
        }
    }

}  // namespace BECore
