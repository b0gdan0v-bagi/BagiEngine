#include "WebGpuDevice.h"

#include <BECore/Logger/LogEvent.h>
#include <BECore/Renderer/Gpu/GpuValidation.h>
#include <CoreWebGpu/WebGpuRendererBackend.h>

namespace BECore {

    namespace {

        constexpr uint32_t kIndicesPerTriangle = 3;
        // The first page of a ring; a frame that needs more gets more pages
        constexpr uint32_t kConstantsPageBytes = 64 * 1024;
        constexpr uint32_t kGeometryPageBytes = 1024 * 1024;
        // What a vertex and an index offset are multiples of
        constexpr uint32_t kGeometryAlignment = 4;
        constexpr uint32_t kStoragePageBytes = 256 * 1024;
        // The smallest size a storage block is bound with
        constexpr uint64_t kMinStorageBindingBytes = 256;

        // A bind group fixes how much of the buffer the shader sees, so a block is bound with the next power of two of its size: a palette
        // that changes a little from frame to frame keeps its group
        uint64_t StorageBindingBytes(size_t blockBytes) {
            uint64_t bytes = kMinStorageBindingBytes;
            while (bytes < blockBytes) {
                bytes *= 2;
            }
            return bytes;
        }

        WGPUIndexFormat ToWebGpuIndexFormat(IndexType type) {
            return type == IndexType::Uint16 ? WGPUIndexFormat_Uint16 : WGPUIndexFormat_Uint32;
        }

    }  // namespace

    WebGpuDevice::WebGpuDevice()
        : _constants(WGPUBufferUsage_Uniform, kConstantsPageBytes), _geometry(WGPUBufferUsage_Vertex | WGPUBufferUsage_Index, kGeometryPageBytes),
          _storage(WGPUBufferUsage_Storage, kStoragePageBytes) {
        static uint64_t lastId = 0;  // main thread only
        _id = ++lastId;
    }

    void WebGpuDevice::Initialize(WebGpuRendererBackend& backend, WebGpuResources& resources, WGPUDevice device, const WGPULimits& limits) {
        _backend = &backend;
        _resources = &resources;
        _device = device;
        _maxTextureSide = limits.maxTextureDimension2D;
        _maxBufferBytes = limits.maxBufferSize;
        _bindings.Initialize(device);
        _constants.Initialize(device, limits.minUniformBufferOffsetAlignment, limits.maxBufferSize);
        _geometry.Initialize(device, kGeometryAlignment, limits.maxBufferSize);
        _storage.Initialize(device, limits.minStorageBufferOffsetAlignment, limits.maxBufferSize);
    }

    void WebGpuDevice::Destroy() {
        if (_backend == nullptr) {
            return;
        }
        _pass = WebGpuPassState::Closed;
        _ownPass.reset();
        _encoder = nullptr;
        _bound = {};
        _passDepth = {};
        _passTarget = {};
        _instanceBlocks.clear();
        _storageBlocks.clear();
        _bindings.Destroy();
        _constants.Destroy();
        _geometry.Destroy();
        _storage.Destroy();
        _backend = nullptr;
        _resources = nullptr;
        _device = nullptr;
    }

    void WebGpuDevice::BeginFrame() {
        _pass = WebGpuPassState::Closed;
        _bound = {};
        ++_frame;
        _instanceBlocks.clear();
        _storageBlocks.clear();
        _bindings.BeginFrame();
        _constants.BeginFrame();
        _geometry.BeginFrame();
        _storage.BeginFrame();
    }

    void WebGpuDevice::ClosePassAtPresent() {
        if (_pass == WebGpuPassState::Recording) {
            Report(WebGpuFault::PassOrder, "Present() found a pass still open (BeginPass() without EndPass()), it is ended");
            EndPass();
        }
        _pass = WebGpuPassState::Closed;
    }

    void WebGpuDevice::UploadFrameData(WGPUQueue queue) {
        _constants.Upload(queue);
        _geometry.Upload(queue);
        _storage.Upload(queue);
    }

    void WebGpuDevice::RecordInto2DPass(PassKey<WebGpuRendererBackend>, WGPURenderPassEncoder pass, uint32_t width, uint32_t height, bool newPass, FunctionRef<void()> record) {
        ASSERT(_backend != nullptr && _pass == WebGpuPassState::Closed);
        _pass = WebGpuPassState::In2DPass;
        _passHasColor = true;
        _passDepth = {};
        _passTarget = {};
        if (newPass) {
            StartTarget(pass, width, height);
        }
        record();
        _pass = WebGpuPassState::Closed;
    }

    IntrusivePtr<IGpuBuffer> WebGpuDevice::CreateBuffer(const BufferDesc& desc, Span<const std::byte> initial) {
        if (_backend == nullptr) {
            return {};
        }
        return WebGpuBuffer::Create(_device, _id, _maxBufferBytes, desc, initial);
    }

    std::expected<IntrusivePtr<IGpuPipeline>, String> WebGpuDevice::CreatePipeline(const PipelineDesc& desc) {
        if (_backend == nullptr) {
            return std::unexpected(String("WebGPU: the backend of the device is destroyed"));
        }
        std::expected<IntrusivePtr<WebGpuPipeline>, String> pipeline = WebGpuPipeline::Create(_device, _bindings, _id, desc);
        if (!pipeline) {
            return std::unexpected(std::move(pipeline.error()));
        }
        return IntrusivePtr<IGpuPipeline>(std::move(*pipeline));
    }

    IntrusivePtr<IGpuDepthTexture> WebGpuDevice::CreateDepthTexture(uint32_t width, uint32_t height) {
        if (_backend == nullptr) {
            return {};
        }
        if (width == 0 || height == 0 || width > _maxTextureSide || height > _maxTextureSide) {
            LOG_ERROR("WebGPU: the device makes no depth texture of {} x {}", width, height);
            return {};
        }
        constexpr WGPUTextureUsage kUsage = WGPUTextureUsage_RenderAttachment | WGPUTextureUsage_TextureBinding;
        return New<WebGpuDepthTexture>(width, height, *_resources, CreateWebGpuImage(_device, WGPUTextureFormat_Depth32Float, width, height, 1, kUsage));
    }

    GpuFrameInstances WebGpuDevice::AddFrameInstances(Span<const std::byte> bytes, uint32_t stride) {
        if (_backend == nullptr || !_backend->IsInFrame({})) {
            return {};
        }
        if (const GpuValidation valid = ValidateFrameInstances(bytes.size(), stride); !valid) {
            Report(WebGpuFault::Buffer, valid.error());
            return {};
        }
        const Optional<WebGpuRingRange> range = _geometry.Add(bytes);
        if (!range) {
            return {};  // logged
        }
        const GpuFrameInstances handle{static_cast<uint32_t>(bytes.size() / stride), stride, static_cast<uint32_t>(_instanceBlocks.size()), _frame};
        _instanceBlocks.push_back({handle, *range});
        _backend->CountGpuUpload({}, bytes.size());
        return handle;
    }

    GpuFrameStorage WebGpuDevice::AddFrameStorage(Span<const std::byte> bytes, uint32_t stride) {
        if (_backend == nullptr || !_backend->IsInFrame({})) {
            return {};
        }
        if (const GpuValidation valid = ValidateFrameStorage(bytes.size(), stride); !valid) {
            Report(WebGpuFault::Buffer, valid.error());
            return {};
        }
        const uint64_t bindingBytes = StorageBindingBytes(bytes.size());
        const Optional<WebGpuRingRange> range = _storage.Add(bytes, bindingBytes);
        if (!range) {
            return {};  // logged
        }
        const GpuFrameStorage handle{static_cast<uint32_t>(bytes.size() / stride), stride, static_cast<uint32_t>(_storageBlocks.size()), _frame};
        _storageBlocks.push_back({handle, *range, bindingBytes});
        _backend->CountGpuUpload({}, bytes.size());
        return handle;
    }

    void WebGpuDevice::Report(WebGpuFault fault, StringView reason) {
        const uint32_t bit = 1u << +fault;
        if ((_reportedFaults & bit) == 0) {
            _reportedFaults |= bit;
            LOG_ERROR("WebGpuDevice: {}; the call is dropped (said once for this kind of fault)", reason);
        }
    }

    bool WebGpuDevice::RequirePass(StringView call) {
        if (_backend != nullptr && _pass == WebGpuPassState::Closed) {
            Report(WebGpuFault::PassOrder, Format("{} outside a pass", call));
        }
        return _pass == WebGpuPassState::Recording || _pass == WebGpuPassState::In2DPass;
    }

    bool WebGpuDevice::SupportsColorFormat(ColorFormat format) const {
        // Every WebGPU device draws into RGBA16Float
        return format == ColorFormat::Output || _backend != nullptr;
    }

    void WebGpuDevice::BeginPass(const PassDesc& desc) {
        BE_PROFILE_SCOPE("WebGpuDevice::BeginPass");
        if (_backend == nullptr) {
            return;
        }
        if (_pass != WebGpuPassState::Closed) {
            if (_pass == WebGpuPassState::Recording) {
                Report(WebGpuFault::PassOrder, "BeginPass inside a pass");
            }
            return;
        }
        _backend->Flush();  // the 2D quads gathered before the pass are drawn before it
        _backend->EndDrawPass({});
        if (!_backend->IsInFrame({})) {
            _pass = WebGpuPassState::Skipped;
            return;
        }
        if (const GpuValidation valid = ValidatePassDesc(desc); !valid) {
            Report(WebGpuFault::Pass, valid.error());
            return;
        }
        WebGpuColorTarget target;
        if (desc.colorAttachment) {
            const std::expected<WebGpuColorTarget, StringView> found = _backend->FindGpuColorTarget({}, desc);
            if (!found) {
                Report(WebGpuFault::Pass, found.error());
                return;
            }
            target = *found;
        }
        WebGpuDepthTexture* depth = nullptr;
        if (desc.depth) {
            depth = dynamic_cast<WebGpuDepthTexture*>(desc.depth->texture);
            if (depth == nullptr || !depth->IsOwnedBy(*_resources)) {
                Report(WebGpuFault::Pass, "the depth texture of the pass is not one of this device");
                return;
            }
            // A depth-only pass has the size of its depth texture
            if (!desc.colorAttachment) {
                target.width = depth->GetWidth();
                target.height = depth->GetHeight();
            } else if (const GpuValidation fits = ValidateDepthSize(depth->GetWidth(), depth->GetHeight(), target.width, target.height); !fits) {
                Report(WebGpuFault::Pass, fits.error());
                return;
            }
        }

        WGPURenderPassColorAttachment color = WGPU_RENDER_PASS_COLOR_ATTACHMENT_INIT;
        WGPURenderPassDescriptor descriptor = WGPU_RENDER_PASS_DESCRIPTOR_INIT;
        if (desc.colorAttachment) {
            color.view = target.view;
            // There is no load that keeps nothing
            color.loadOp = target.loadOp == PassLoadOp::Load ? WGPULoadOp_Load : WGPULoadOp_Clear;
            color.storeOp = WGPUStoreOp_Store;
            color.clearValue = {target.clearColor.x, target.clearColor.y, target.clearColor.z, target.clearColor.w};
            descriptor.colorAttachmentCount = 1;
            descriptor.colorAttachments = &color;
        }
        WGPURenderPassDepthStencilAttachment attachment = WGPU_RENDER_PASS_DEPTH_STENCIL_ATTACHMENT_INIT;
        if (depth != nullptr) {
            // A texture nothing has written has no content to load
            const bool load = desc.depth->loadOp == PassLoadOp::Load && depth->IsWritten();
            attachment.view = depth->GetView();
            attachment.depthLoadOp = load ? WGPULoadOp_Load : WGPULoadOp_Clear;
            attachment.depthStoreOp = WGPUStoreOp_Store;
            attachment.depthClearValue = desc.depth->clearValue;
            descriptor.depthStencilAttachment = &attachment;
            depth->MarkWritten();
        }
        if (desc.colorAttachment) {
            _backend->MarkColorWritten({}, target.renderTarget);
        }
        descriptor.timestampWrites = _backend->NextPassTimestamps({});
        _ownPass.reset(wgpuCommandEncoderBeginRenderPass(_backend->FrameEncoder({}), &descriptor));
        _pass = WebGpuPassState::Recording;
        _passHasColor = desc.colorAttachment;
        _passDepth = IntrusivePtr<WebGpuDepthTexture>(depth);
        _passTarget = IntrusivePtr<WebGpuRenderTarget>(target.renderTarget);
        StartTarget(_ownPass.get(), target.width, target.height);
    }

    void WebGpuDevice::StartTarget(WGPURenderPassEncoder pass, uint32_t width, uint32_t height) {
        _encoder = pass;
        _targetWidth = width;
        _targetHeight = height;
        _viewportEmpty = false;
        _scissorEmpty = false;
        _bound = {};
    }

    void WebGpuDevice::EndPass() {
        if (_pass == WebGpuPassState::Skipped) {
            _pass = WebGpuPassState::Closed;
            return;
        }
        if (!RequirePass("EndPass")) {
            return;
        }
        if (_ownPass) {
            wgpuRenderPassEncoderEnd(_ownPass.get());
            _ownPass.reset();
        }
        _encoder = nullptr;
        _passDepth = {};
        _passTarget = {};
        _pass = WebGpuPassState::Closed;
        _bound = {};
    }

    void WebGpuDevice::SetPipeline(IGpuPipeline& pipeline) {
        if (!RequirePass("SetPipeline")) {
            return;
        }
        auto* webGpuPipeline = dynamic_cast<WebGpuPipeline*>(&pipeline);
        if (webGpuPipeline == nullptr || !webGpuPipeline->IsOwnedBy(_id)) {
            Report(WebGpuFault::Pipeline, "the pipeline is not one of this device");
            return;
        }
        if (const GpuValidation fits =
                ValidatePipelineInPass(webGpuPipeline->GetDesc(), _passHasColor, static_cast<bool>(_passDepth), _passTarget ? _passTarget->GetColorFormat() : ColorFormat::Output);
            !fits) {
            Report(WebGpuFault::Pipeline, fits.error());
            return;
        }
        _bound.pipeline = IntrusivePtr<WebGpuPipeline>(webGpuPipeline);
        _bound.constantsSet = {};
    }

    WebGpuBuffer* WebGpuDevice::FindBuffer(IGpuBuffer& buffer, BufferUsage usage) {
        auto* webGpuBuffer = dynamic_cast<WebGpuBuffer*>(&buffer);
        if (webGpuBuffer == nullptr || !webGpuBuffer->IsOwnedBy(_id) || buffer.GetDesc().usage != usage) {
            Report(WebGpuFault::Buffer, usage == BufferUsage::Vertex ? "SetVertexBuffer got no vertex buffer of this device" : "SetIndexBuffer got no index buffer of this device");
            return nullptr;
        }
        return webGpuBuffer;
    }

    void WebGpuDevice::SetVertexBuffer(IGpuBuffer& buffer) {
        if (!RequirePass("SetVertexBuffer")) {
            return;
        }
        if (WebGpuBuffer* found = FindBuffer(buffer, BufferUsage::Vertex)) {
            _bound.vertexBuffer = found->GetHandle();
            _bound.vertexOffset = 0;
            _bound.vertexBytes = buffer.GetDesc().size;
            _bound.heldVertices = IntrusivePtr<WebGpuBuffer>(found);
        }
    }

    void WebGpuDevice::SetIndexBuffer(IGpuBuffer& buffer, IndexType type) {
        if (!RequirePass("SetIndexBuffer")) {
            return;
        }
        if (WebGpuBuffer* found = FindBuffer(buffer, BufferUsage::Index)) {
            _bound.indexBuffer = found->GetHandle();
            _bound.indexOffset = 0;
            _bound.indexType = type;
            _bound.indexCapacity = buffer.GetDesc().size / IndexTypeSize(type);
            _bound.indexBytes = uint64_t{_bound.indexCapacity} * IndexTypeSize(type);
            _bound.heldIndices = IntrusivePtr<WebGpuBuffer>(found);
        }
    }

    void WebGpuDevice::SetFrameGeometry(Span<const std::byte> vertices, Span<const uint32_t> indices) {
        if (!RequirePass("SetFrameGeometry")) {
            return;
        }
        if (const GpuValidation valid = ValidateFrameGeometry(vertices.size(), indices.size()); !valid) {
            Report(WebGpuFault::Buffer, valid.error());
            return;
        }
        const Span<const std::byte> indexBytes{reinterpret_cast<const std::byte*>(indices.data()), indices.size_bytes()};
        const Optional<WebGpuRingRange> vertexRange = _geometry.Add(vertices);
        const Optional<WebGpuRingRange> indexRange = _geometry.Add(indexBytes);
        _bound.heldVertices = {};
        _bound.heldIndices = {};
        if (!vertexRange || !indexRange) {
            // Logged. A draw that follows is dropped, not made of the geometry bound before
            _bound.vertexBuffer = nullptr;
            _bound.indexCapacity = 0;
            return;
        }
        _bound.vertexBuffer = vertexRange->buffer;
        _bound.vertexOffset = vertexRange->offset;
        _bound.vertexBytes = vertices.size();
        _bound.indexBuffer = indexRange->buffer;
        _bound.indexOffset = indexRange->offset;
        _bound.indexBytes = indexBytes.size();
        _bound.indexType = IndexType::Uint32;
        _bound.indexCapacity = static_cast<uint32_t>(indices.size());
        _backend->CountGpuUpload({}, vertices.size() + indexBytes.size());
    }

    void WebGpuDevice::SetFrameInstances(const GpuFrameInstances& instances, uint32_t firstInstance) {
        if (!RequirePass("SetFrameInstances")) {
            return;
        }
        if (instances.Empty()) {
            _bound.instances = {};
            return;
        }
        if (instances.index >= _instanceBlocks.size() || _instanceBlocks[instances.index].handle != instances) {
            Report(WebGpuFault::Buffer, "SetFrameInstances got a block this frame did not add");
            return;
        }
        if (const GpuValidation inside = ValidateFirstInstance(firstInstance, instances.count); !inside) {
            Report(WebGpuFault::Buffer, inside.error());
            return;
        }
        // The binding starts at the first instance rather than the draw, so that a shader's instance index counts from 0 as on WebGL
        const WebGpuRingRange& range = _instanceBlocks[instances.index].range;
        _bound.instances = instances;
        _bound.firstInstance = firstInstance;
        _bound.instanceBuffer = range.buffer;
        _bound.instanceOffset = range.offset + uint64_t{firstInstance} * instances.stride;
        _bound.instanceBytes = uint64_t{instances.count - firstInstance} * instances.stride;
        _bound.heldInstances = {};
    }

    void WebGpuDevice::SetInstanceBuffer(IGpuBuffer& buffer, uint32_t stride, uint32_t firstInstance) {
        if (!RequirePass("SetInstanceBuffer")) {
            return;
        }
        auto* webGpuBuffer = dynamic_cast<WebGpuBuffer*>(&buffer);
        if (webGpuBuffer == nullptr || !webGpuBuffer->IsOwnedBy(_id)) {
            Report(WebGpuFault::Buffer, "SetInstanceBuffer got no vertex buffer of this device");
            return;
        }
        if (const GpuValidation valid = ValidateInstanceBuffer(buffer.GetDesc(), stride, firstInstance); !valid) {
            Report(WebGpuFault::Buffer, valid.error());
            return;
        }
        const uint32_t count = buffer.GetDesc().size / stride;
        _bound.instances = {count, stride};
        _bound.firstInstance = firstInstance;
        _bound.instanceBuffer = webGpuBuffer->GetHandle();
        _bound.instanceOffset = uint64_t{firstInstance} * stride;
        _bound.instanceBytes = uint64_t{count - firstInstance} * stride;
        _bound.heldInstances = IntrusivePtr<WebGpuBuffer>(webGpuBuffer);
    }

    void WebGpuDevice::SetFrameStorage(const GpuFrameStorage& storage) {
        if (!RequirePass("SetFrameStorage")) {
            return;
        }
        if (storage.Empty()) {
            _bound.storage = {};
            return;
        }
        if (storage.index >= _storageBlocks.size() || _storageBlocks[storage.index].handle != storage) {
            Report(WebGpuFault::Buffer, "SetFrameStorage got a block this frame did not add");
            return;
        }
        const StorageBlock& block = _storageBlocks[storage.index];
        _bound.storage = storage;
        _bound.storageRange = block.range;
        _bound.storageBindingBytes = block.bindingBytes;
    }

    bool WebGpuDevice::CheckSlot(uint32_t slot) {
        if (slot >= kMaxTextureSlots) {
            Report(WebGpuFault::Texture, Format("texture slot {} is past the {} slots", slot, kMaxTextureSlots));
            return false;
        }
        return true;
    }

    void WebGpuDevice::ClearSlot(uint32_t slot) {
        _bound.textures[slot] = {};
        _bound.depthTextures[slot] = {};
        _bound.targetTextures[slot] = {};
        _bound.samplings[slot] = {};
    }

    void WebGpuDevice::SetTexture(uint32_t slot, ITexture& texture, const TextureSampling& sampling) {
        if (!RequirePass("SetTexture") || !CheckSlot(slot)) {
            return;
        }
        auto* webGpuTexture = dynamic_cast<WebGpuTexture*>(&texture);
        if (webGpuTexture == nullptr || !webGpuTexture->IsOwnedBy(*_resources)) {
            Report(WebGpuFault::Texture, "SetTexture got no loaded texture of this backend");
            return;
        }
        ClearSlot(slot);
        _bound.textures[slot] = IntrusivePtr<WebGpuTexture>(webGpuTexture);
        _bound.samplings[slot] = {sampling.wrap, ClampAnisotropy(sampling.anisotropy, GetMaxAnisotropy())};
    }

    void WebGpuDevice::SetDepthTexture(uint32_t slot, IGpuDepthTexture& texture) {
        if (!RequirePass("SetDepthTexture") || !CheckSlot(slot)) {
            return;
        }
        auto* depth = dynamic_cast<WebGpuDepthTexture*>(&texture);
        if (depth == nullptr || !depth->IsOwnedBy(*_resources)) {
            Report(WebGpuFault::Texture, "SetDepthTexture got no depth texture of this device");
            return;
        }
        if (_passDepth.Get() == depth) {
            Report(WebGpuFault::Texture, "SetDepthTexture got the depth attachment of the open pass");
            return;
        }
        if (!depth->IsWritten()) {
            Report(WebGpuFault::Texture, "SetDepthTexture got a depth texture no earlier pass has written");
            return;
        }
        ClearSlot(slot);
        _bound.depthTextures[slot] = IntrusivePtr<WebGpuDepthTexture>(depth);
    }

    void WebGpuDevice::SetTargetTexture(uint32_t slot, IRenderTarget& target) {
        if (!RequirePass("SetTargetTexture")) {
            return;
        }
        auto* webGpuTarget = dynamic_cast<WebGpuRenderTarget*>(&target);
        if (webGpuTarget == nullptr || !webGpuTarget->IsOwnedBy(*_resources)) {
            Report(WebGpuFault::Texture, "SetTargetTexture got no render target of this device");
            return;
        }
        if (const GpuValidation valid = ValidateTargetTexture(slot, _passTarget.Get() == webGpuTarget, webGpuTarget->IsWritten()); !valid) {
            Report(WebGpuFault::Texture, valid.error());
            return;
        }
        ClearSlot(slot);
        _bound.targetTextures[slot] = IntrusivePtr<WebGpuRenderTarget>(webGpuTarget);
    }

    void WebGpuDevice::SetConstants(ConstantsSlot slot, Span<const std::byte> bytes) {
        if (!RequirePass("SetConstants")) {
            return;
        }
        if (!_bound.pipeline) {
            Report(WebGpuFault::Constants, "SetConstants without a pipeline");
            return;
        }
        if (const GpuValidation valid = ValidateConstants(_bound.pipeline->GetDesc(), slot, bytes.size()); !valid) {
            Report(WebGpuFault::Constants, valid.error());
            return;
        }
        if (bytes.empty()) {
            return;  // the pipeline declares no such block
        }
        // A range of its own at every set: the draws recorded so far keep theirs
        const Optional<WebGpuRingRange> range = _constants.Add(bytes);
        _bound.constantsSet[+slot] = range.has_value();
        if (range) {
            _bound.constants[+slot] = *range;
        }
    }

    void WebGpuDevice::SetViewport(const Rect& rect) {
        if (!RequirePass("SetViewport")) {
            return;
        }
        const Optional<Rect> inside = ViewportInTarget(rect, _targetWidth, _targetHeight);
        _viewportEmpty = !inside;
        if (inside) {
            wgpuRenderPassEncoderSetViewport(_encoder, inside->x, inside->y, inside->w, inside->h, 0.0f, 1.0f);
        }
    }

    void WebGpuDevice::SetScissor(const Rect& rect) {
        if (!RequirePass("SetScissor")) {
            return;
        }
        const Optional<GpuPixelRect> inside = ScissorInTarget(rect, _targetWidth, _targetHeight);
        _scissorEmpty = !inside;
        if (inside) {
            wgpuRenderPassEncoderSetScissorRect(_encoder, inside->x, inside->y, inside->width, inside->height);
        }
    }

    bool WebGpuDevice::HasAllInputs() {
        if (const GpuValidation set = ValidateConstantsSet(_bound.pipeline->GetDesc(), _bound.constantsSet); !set) {
            Report(WebGpuFault::Draw, set.error());
            return false;
        }
        for (uint32_t slot = 0; slot < _bound.pipeline->GetTextureSlotCount(); ++slot) {
            const bool texture = _bound.textures[slot] && _bound.textures[slot]->GetView();
            const bool depth = _bound.depthTextures[slot] && _bound.depthTextures[slot]->GetView();
            const bool target = _bound.targetTextures[slot] && _bound.targetTextures[slot]->GetView();
            if (!texture && !depth && !target) {
                Report(WebGpuFault::Draw, Format("DrawIndexed without a texture in slot {}, which the shader reads", slot));
                return false;
            }
        }
        if (const GpuValidation fits = ValidateStorageDraw(_bound.pipeline->GetDesc(), _bound.storage); !fits) {
            Report(WebGpuFault::Draw, fits.error());
            return false;
        }
        return true;
    }

    void WebGpuDevice::BindForDraw() {
        const PipelineDesc& desc = _bound.pipeline->GetDesc();
        WebGpuBindings::Textures textures;
        textures.count = _bound.pipeline->GetTextureSlotCount();
        textures.samplings = _bound.samplings;
        for (uint32_t slot = 0; slot < textures.count; ++slot) {
            if (const WebGpuDepthTexture* depth = _bound.depthTextures[slot].Get()) {
                textures.serials[slot] = depth->GetImageSerial();
                textures.views[slot] = depth->GetView();
                textures.depthSlots |= 1u << slot;
            } else if (const WebGpuRenderTarget* target = _bound.targetTextures[slot].Get()) {
                textures.serials[slot] = target->GetImageSerial();
                textures.views[slot] = target->GetView();
            } else {
                textures.serials[slot] = _bound.textures[slot]->GetImageSerial();
                textures.views[slot] = _bound.textures[slot]->GetView();
            }
        }
        wgpuRenderPassEncoderSetPipeline(_encoder, _bound.pipeline->GetHandle(_device, _bindings, textures.depthSlots));

        // The offsets follow the order of the bindings: Frame, the storage block, Draw
        const uint64_t storageBytes = desc.storageStride != 0 ? _bound.storageBindingBytes : 0;
        Array<uint32_t, kConstantsSlotCount + 1> offsets{};
        size_t offsetCount = 0;
        if (desc.frameConstantsSize != 0) {
            offsets[offsetCount++] = _bound.constants[+ConstantsSlot::Frame].offset;
        }
        if (storageBytes != 0) {
            offsets[offsetCount++] = _bound.storageRange.offset;
        }
        if (desc.drawConstantsSize != 0) {
            offsets[offsetCount++] = _bound.constants[+ConstantsSlot::Draw].offset;
        }
        const WGPUBindGroup constants = _bindings.FindConstantsGroup(desc.frameConstantsSize, desc.drawConstantsSize, storageBytes, _bound.constants[+ConstantsSlot::Frame],
                                                                     _bound.constants[+ConstantsSlot::Draw], _bound.storageRange);
        wgpuRenderPassEncoderSetBindGroup(_encoder, 0, constants, offsetCount, offsets.data());

        if (textures.count != 0) {
            wgpuRenderPassEncoderSetBindGroup(_encoder, 1, _bindings.FindTextureGroup(textures), 0, nullptr);
        }

        if (desc.vertexLayout.stride != 0) {
            wgpuRenderPassEncoderSetVertexBuffer(_encoder, 0, _bound.vertexBuffer, _bound.vertexOffset, _bound.vertexBytes);
        }
        if (desc.IsInstanced()) {
            const uint32_t buffer = desc.vertexLayout.stride != 0 ? 1 : 0;
            wgpuRenderPassEncoderSetVertexBuffer(_encoder, buffer, _bound.instanceBuffer, _bound.instanceOffset, _bound.instanceBytes);
        }
        wgpuRenderPassEncoderSetIndexBuffer(_encoder, _bound.indexBuffer, ToWebGpuIndexFormat(_bound.indexType), _bound.indexOffset, _bound.indexBytes);
    }

    void WebGpuDevice::DrawIndexedInstanced(uint32_t indexCount, uint32_t firstIndex, int32_t vertexOffset, uint32_t instanceCount) {
        if (!RequirePass("DrawIndexed")) {
            return;
        }
        if (!_bound.pipeline) {
            Report(WebGpuFault::Draw, "DrawIndexed without a pipeline");
            return;
        }
        if (_bound.vertexBuffer == nullptr || _bound.indexCapacity == 0) {
            Report(WebGpuFault::Draw, "DrawIndexed without a vertex buffer and an index buffer");
            return;
        }
        if (!HasAllInputs()) {
            return;
        }
        if (const GpuValidation inside = ValidateIndexRange(indexCount, firstIndex, _bound.indexCapacity); !inside) {
            Report(WebGpuFault::Draw, inside.error());
            return;
        }
        if (const GpuValidation fits = ValidateInstancedDraw(_bound.pipeline->GetDesc(), _bound.instances, _bound.firstInstance, instanceCount); !fits) {
            Report(WebGpuFault::Draw, fits.error());
            return;
        }
        if (indexCount == 0 || instanceCount == 0 || _viewportEmpty || _scissorEmpty) {
            return;
        }
        BindForDraw();
        wgpuRenderPassEncoderDrawIndexed(_encoder, indexCount, instanceCount, firstIndex, vertexOffset, 0);
        if (_pass == WebGpuPassState::Recording) {
            const ITexture* texture = _bound.pipeline->GetTextureSlotCount() > 0 ? _bound.textures[0].Get() : nullptr;
            _backend->CountGpuDraw({}, texture, indexCount / kIndicesPerTriangle, instanceCount);
        }
    }

}  // namespace BECore
