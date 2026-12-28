#include "WebGpuDevice.h"

#include <BECore/Logger/LogEvent.h>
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
        _recorder.Stop();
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
        _recorder.BeginFrame();
        _bound = {};
        _instanceBlocks.clear();
        _storageBlocks.clear();
        _bindings.BeginFrame();
        _constants.BeginFrame();
        _geometry.BeginFrame();
        _storage.BeginFrame();
    }

    void WebGpuDevice::ClosePassAtPresent() {
        if (_recorder.IsPassLeftOpen()) {
            EndPass();
        }
    }

    void WebGpuDevice::UploadFrameData(WGPUQueue queue) {
        _constants.Upload(queue);
        _geometry.Upload(queue);
        _storage.Upload(queue);
    }

    void WebGpuDevice::RecordInto2DPass(PassKey<WebGpuRendererBackend>, WGPURenderPassEncoder pass, uint32_t width, uint32_t height, bool newPass, FunctionRef<void()> record) {
        ASSERT(_backend != nullptr && _recorder.GetState() == GpuPassState::Closed);
        // The encoder of a new pass has the viewport and the scissor of the whole target
        _recorder.Enter2DPass(width, height, newPass);
        _encoder = pass;
        if (newPass) {
            _bound = {};
        }
        record();
        _recorder.Leave2DPass();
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
        if (_backend == nullptr || !_backend->IsInFrame({}) || !_recorder.AcceptsInstanceData(bytes.size(), stride)) {
            return {};
        }
        const Optional<WebGpuRingRange> range = _geometry.Add(bytes);
        if (!range) {
            return {};  // logged
        }
        const GpuFrameInstances handle = _recorder.AddInstanceBlock(static_cast<uint32_t>(bytes.size() / stride), stride);
        _instanceBlocks.push_back(*range);
        _backend->CountGpuUpload({}, bytes.size());
        return handle;
    }

    GpuFrameStorage WebGpuDevice::AddFrameStorage(Span<const std::byte> bytes, uint32_t stride) {
        if (_backend == nullptr || !_backend->IsInFrame({}) || !_recorder.AcceptsStorageData(bytes.size(), stride)) {
            return {};
        }
        const uint64_t bindingBytes = StorageBindingBytes(bytes.size());
        const Optional<WebGpuRingRange> range = _storage.Add(bytes, bindingBytes);
        if (!range) {
            return {};  // logged
        }
        const GpuFrameStorage handle = _recorder.AddStorageBlock(static_cast<uint32_t>(bytes.size() / stride), stride);
        _storageBlocks.push_back({*range, bindingBytes});
        _backend->CountGpuUpload({}, bytes.size());
        return handle;
    }

    bool WebGpuDevice::SupportsColorFormat(ColorFormat format) const {
        // Every WebGPU device draws into RGBA16Float
        return format == ColorFormat::Output || _backend != nullptr;
    }

    void WebGpuDevice::BeginPass(const PassDesc& desc) {
        BE_PROFILE_SCOPE("WebGpuDevice::BeginPass");
        if (!_recorder.MayBeginPass()) {
            return;
        }
        _backend->Flush();  // the 2D quads gathered before the pass are drawn before it
        _backend->EndDrawPass({});
        if (!_backend->IsInFrame({})) {
            _recorder.SkipPass();
            return;
        }
        if (!_recorder.AcceptsPass(desc)) {
            return;
        }
        WebGpuColorTarget target;
        if (desc.colorAttachment) {
            const std::expected<WebGpuColorTarget, StringView> found = _backend->FindGpuColorTarget({}, desc);
            if (!found) {
                _recorder.Report(GpuFault::Pass, found.error());
                return;
            }
            target = *found;
        }
        WebGpuDepthTexture* depth = nullptr;
        if (desc.depth) {
            depth = dynamic_cast<WebGpuDepthTexture*>(desc.depth->texture);
            if (depth == nullptr || !depth->IsOwnedBy(*_resources)) {
                _recorder.Report(GpuFault::Pass, "the depth texture of the pass is not one of this device");
                return;
            }
            // A depth-only pass has the size of its depth texture
            if (!desc.colorAttachment) {
                target.width = depth->GetWidth();
                target.height = depth->GetHeight();
            } else if (!_recorder.AcceptsDepthSize(*depth, target.width, target.height)) {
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
        _recorder.OpenPass({.width = target.width,
                            .height = target.height,
                            .hasColor = desc.colorAttachment,
                            .colorFormat = target.renderTarget != nullptr ? target.renderTarget->GetColorFormat() : ColorFormat::Output,
                            .target = target.renderTarget,
                            .depth = depth});
        _passDepth = IntrusivePtr<WebGpuDepthTexture>(depth);
        _passTarget = IntrusivePtr<WebGpuRenderTarget>(target.renderTarget);
        _encoder = _ownPass.get();
        _bound = {};
    }

    void WebGpuDevice::EndPass() {
        if (!_recorder.EndPass()) {
            return;
        }
        if (_ownPass) {
            wgpuRenderPassEncoderEnd(_ownPass.get());
            _ownPass.reset();
        }
        _encoder = nullptr;
        _passDepth = {};
        _passTarget = {};
        _bound = {};
    }

    void WebGpuDevice::SetPipeline(IGpuPipeline& pipeline) {
        if (!_recorder.RequirePass("SetPipeline")) {
            return;
        }
        auto* webGpuPipeline = dynamic_cast<WebGpuPipeline*>(&pipeline);
        if (webGpuPipeline == nullptr || !webGpuPipeline->IsOwnedBy(_id)) {
            _recorder.Report(GpuFault::Pipeline, "the pipeline is not one of this device");
            return;
        }
        if (!_recorder.BindPipeline(webGpuPipeline->GetDesc(), webGpuPipeline->GetTextureSlotCount())) {
            return;
        }
        _bound.pipeline = IntrusivePtr<WebGpuPipeline>(webGpuPipeline);
    }

    WebGpuBuffer* WebGpuDevice::FindBuffer(IGpuBuffer& buffer, StringView refusal) {
        auto* webGpuBuffer = dynamic_cast<WebGpuBuffer*>(&buffer);
        if (webGpuBuffer == nullptr || !webGpuBuffer->IsOwnedBy(_id)) {
            _recorder.Report(GpuFault::Buffer, refusal);
            return nullptr;
        }
        return webGpuBuffer;
    }

    void WebGpuDevice::SetVertexBuffer(IGpuBuffer& buffer) {
        if (!_recorder.RequirePass("SetVertexBuffer")) {
            return;
        }
        WebGpuBuffer* found = FindBuffer(buffer, "SetVertexBuffer got no vertex buffer of this device");
        if (found == nullptr || !_recorder.BindVertexBuffer(buffer.GetDesc())) {
            return;
        }
        _bound.vertexBuffer = found->GetHandle();
        _bound.vertexOffset = 0;
        _bound.vertexBytes = buffer.GetDesc().size;
        _bound.heldVertices = IntrusivePtr<WebGpuBuffer>(found);
    }

    void WebGpuDevice::SetIndexBuffer(IGpuBuffer& buffer, IndexType type) {
        if (!_recorder.RequirePass("SetIndexBuffer")) {
            return;
        }
        WebGpuBuffer* found = FindBuffer(buffer, "SetIndexBuffer got no index buffer of this device");
        if (found == nullptr || !_recorder.BindIndexBuffer(buffer.GetDesc(), type)) {
            return;
        }
        _bound.indexBuffer = found->GetHandle();
        _bound.indexOffset = 0;
        _bound.indexType = type;
        _bound.indexBytes = uint64_t{buffer.GetDesc().size / IndexTypeSize(type)} * IndexTypeSize(type);
        _bound.heldIndices = IntrusivePtr<WebGpuBuffer>(found);
    }

    void WebGpuDevice::SetFrameGeometry(Span<const std::byte> vertices, Span<const uint32_t> indices) {
        if (!_recorder.RequirePass("SetFrameGeometry") || !_recorder.AcceptsFrameGeometry(vertices.size(), indices.size())) {
            return;
        }
        const Span<const std::byte> indexBytes{reinterpret_cast<const std::byte*>(indices.data()), indices.size_bytes()};
        const Optional<WebGpuRingRange> vertexRange = _geometry.Add(vertices);
        const Optional<WebGpuRingRange> indexRange = _geometry.Add(indexBytes);
        _bound.heldVertices = {};
        _bound.heldIndices = {};
        if (!vertexRange || !indexRange) {
            _recorder.GiveUpFrameGeometry();  // logged
            return;
        }
        _bound.vertexBuffer = vertexRange->buffer;
        _bound.vertexOffset = vertexRange->offset;
        _bound.vertexBytes = vertices.size();
        _bound.indexBuffer = indexRange->buffer;
        _bound.indexOffset = indexRange->offset;
        _bound.indexBytes = indexBytes.size();
        _bound.indexType = IndexType::Uint32;
        _recorder.BindFrameGeometry(static_cast<uint32_t>(indices.size()));
        _backend->CountGpuUpload({}, vertices.size() + indexBytes.size());
    }

    void WebGpuDevice::SetFrameInstances(const GpuFrameInstances& instances, uint32_t firstInstance) {
        if (!_recorder.RequirePass("SetFrameInstances") || !_recorder.BindFrameInstances(instances, firstInstance) || instances.Empty()) {
            return;
        }
        // The binding starts at the first instance rather than the draw, so that a shader's instance index counts from 0 as on WebGL
        const WebGpuRingRange& range = _instanceBlocks[instances.index];
        _bound.instanceBuffer = range.buffer;
        _bound.instanceOffset = range.offset + uint64_t{firstInstance} * instances.stride;
        _bound.instanceBytes = uint64_t{instances.count - firstInstance} * instances.stride;
        _bound.heldInstances = {};
    }

    void WebGpuDevice::SetInstanceBuffer(IGpuBuffer& buffer, uint32_t stride, uint32_t firstInstance) {
        if (!_recorder.RequirePass("SetInstanceBuffer")) {
            return;
        }
        WebGpuBuffer* found = FindBuffer(buffer, "SetInstanceBuffer got no vertex buffer of this device");
        if (found == nullptr || !_recorder.BindInstanceBuffer(buffer.GetDesc(), stride, firstInstance)) {
            return;
        }
        const uint32_t count = buffer.GetDesc().size / stride;
        _bound.instanceBuffer = found->GetHandle();
        _bound.instanceOffset = uint64_t{firstInstance} * stride;
        _bound.instanceBytes = uint64_t{count - firstInstance} * stride;
        _bound.heldInstances = IntrusivePtr<WebGpuBuffer>(found);
    }

    void WebGpuDevice::SetFrameStorage(const GpuFrameStorage& storage) {
        if (!_recorder.RequirePass("SetFrameStorage") || !_recorder.BindFrameStorage(storage) || storage.Empty()) {
            return;
        }
        const StorageBlock& block = _storageBlocks[storage.index];
        _bound.storageRange = block.range;
        _bound.storageBindingBytes = block.bindingBytes;
    }

    void WebGpuDevice::ClearSlot(uint32_t slot) {
        _bound.textures[slot] = {};
        _bound.depthTextures[slot] = {};
        _bound.targetTextures[slot] = {};
        _bound.samplings[slot] = {};
    }

    void WebGpuDevice::SetTexture(uint32_t slot, ITexture& texture, const TextureSampling& sampling) {
        if (!_recorder.RequirePass("SetTexture") || !_recorder.AcceptsSlot(slot)) {
            return;
        }
        auto* webGpuTexture = dynamic_cast<WebGpuTexture*>(&texture);
        if (webGpuTexture == nullptr || !webGpuTexture->IsOwnedBy(*_resources) || !webGpuTexture->GetView()) {
            _recorder.Report(GpuFault::Texture, "SetTexture got no loaded texture of this backend");
            return;
        }
        _recorder.BindTexture(slot);
        ClearSlot(slot);
        _bound.textures[slot] = IntrusivePtr<WebGpuTexture>(webGpuTexture);
        _bound.samplings[slot] = {sampling.wrap, ClampAnisotropy(sampling.anisotropy, GetMaxAnisotropy())};
    }

    void WebGpuDevice::SetDepthTexture(uint32_t slot, IGpuDepthTexture& texture) {
        if (!_recorder.RequirePass("SetDepthTexture") || !_recorder.AcceptsSlot(slot)) {
            return;
        }
        auto* depth = dynamic_cast<WebGpuDepthTexture*>(&texture);
        if (depth == nullptr || !depth->IsOwnedBy(*_resources) || !depth->GetView()) {
            _recorder.Report(GpuFault::Texture, "SetDepthTexture got no depth texture of this device");
            return;
        }
        if (!_recorder.BindDepthTexture(slot, *depth, depth->IsWritten())) {
            return;
        }
        ClearSlot(slot);
        _bound.depthTextures[slot] = IntrusivePtr<WebGpuDepthTexture>(depth);
    }

    void WebGpuDevice::SetTargetTexture(uint32_t slot, IRenderTarget& target) {
        if (!_recorder.RequirePass("SetTargetTexture")) {
            return;
        }
        auto* webGpuTarget = dynamic_cast<WebGpuRenderTarget*>(&target);
        if (webGpuTarget == nullptr || !webGpuTarget->IsOwnedBy(*_resources) || !webGpuTarget->GetView()) {
            _recorder.Report(GpuFault::Texture, "SetTargetTexture got no render target of this device");
            return;
        }
        if (!_recorder.BindTargetTexture(slot, *webGpuTarget, webGpuTarget->IsWritten())) {
            return;
        }
        ClearSlot(slot);
        _bound.targetTextures[slot] = IntrusivePtr<WebGpuRenderTarget>(webGpuTarget);
    }

    void WebGpuDevice::SetConstants(ConstantsSlot slot, Span<const std::byte> bytes) {
        if (!_recorder.RequirePass("SetConstants") || !_recorder.AcceptsConstants(slot, bytes.size())) {
            return;
        }
        // A range of its own at every set: the draws recorded so far keep theirs
        const Optional<WebGpuRingRange> range = _constants.Add(bytes);
        _recorder.SetConstantsBound(slot, range.has_value());
        if (range) {
            _bound.constants[+slot] = *range;
        }
    }

    void WebGpuDevice::SetViewport(const Rect& rect) {
        if (!_recorder.RequirePass("SetViewport")) {
            return;
        }
        if (const Optional<Rect> inside = _recorder.SetViewport(rect)) {
            wgpuRenderPassEncoderSetViewport(_encoder, inside->x, inside->y, inside->w, inside->h, 0.0f, 1.0f);
        }
    }

    void WebGpuDevice::SetScissor(const Rect& rect) {
        if (!_recorder.RequirePass("SetScissor")) {
            return;
        }
        if (const Optional<GpuPixelRect> inside = _recorder.SetScissor(rect)) {
            wgpuRenderPassEncoderSetScissorRect(_encoder, inside->x, inside->y, inside->width, inside->height);
        }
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
        if (_recorder.CheckDraw(indexCount, firstIndex, instanceCount) != GpuDrawAnswer::Draw) {
            return;
        }
        BindForDraw();
        wgpuRenderPassEncoderDrawIndexed(_encoder, indexCount, instanceCount, firstIndex, vertexOffset, 0);
        if (_recorder.IsRecording()) {
            const ITexture* texture = _bound.pipeline->GetTextureSlotCount() > 0 ? _bound.textures[0].Get() : nullptr;
            _backend->CountGpuDraw({}, texture, indexCount / kIndicesPerTriangle, instanceCount);
        }
    }

}  // namespace BECore
