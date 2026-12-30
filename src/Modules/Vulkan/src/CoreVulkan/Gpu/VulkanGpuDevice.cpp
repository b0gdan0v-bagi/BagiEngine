#include "VulkanGpuDevice.h"

#include <BECore/Logger/LogEvent.h>
#include <BECore/Memory/MemTag.h>
#include <CoreVulkan/Gpu/VulkanGpuBuffer.h>
#include <CoreVulkan/VulkanDevice.h>
#include <CoreVulkan/VulkanRenderTarget.h>
#include <CoreVulkan/VulkanRendererBackend.h>

namespace BECore {

    namespace {

        constexpr uint32_t kIndicesPerTriangle = 3;
        constexpr uint32_t kFrameSet = 0;
        constexpr uint32_t kFirstTextureSet = 1;

        constexpr VkShaderStageFlags kDrawConstantStages = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;

    }  // namespace

    bool VulkanGpuDevice::Initialize(VulkanRendererBackend& backend, const VulkanGpuResources::Setup& setup) {
        if (!_resources.Initialize(setup)) {
            return false;
        }
        _frameConstants.Initialize(*setup.device, _resources.GetSetZeroLayout(kVulkanSetZeroFrame), setup.framesInFlight);
        if (!_frameGeometry.Initialize(*setup.device, setup.framesInFlight)) {
            Destroy();
            return false;
        }
        _vkDevice = setup.device->GetDevice();
        VkPhysicalDeviceProperties properties{};
        vkGetPhysicalDeviceProperties(setup.device->GetPhysicalDevice(), &properties);
        _storageAlignment = properties.limits.minStorageBufferOffsetAlignment;
        _maxAnisotropy = setup.device->GetMaxSamplerAnisotropy();
        for (uint32_t setZero = 0; setZero < kVulkanSetZeroKinds; ++setZero) {
            _frameSets[setZero].Initialize(_vkDevice, _resources.GetSetZeroLayout(setZero), setup.framesInFlight);
        }
        _frameSlot = setup.frameSlot;
        _backend = &backend;
        return true;
    }

    void VulkanGpuDevice::Destroy() {
        _recorder.Stop();
        _bound = {};
        _instanceBlocks.clear();
        _storageBlocks.clear();
        for (VulkanGpuFrameSets& sets : _frameSets) {
            sets.Destroy();
        }
        _frameConstants.Destroy();
        _frameGeometry.Destroy(_vkDevice);
        _resources.Destroy();
        _backend = nullptr;
    }

    void VulkanGpuDevice::BeginFrame(uint32_t slot) {
        _recorder.BeginFrame();
        _bound = {};
        _frameSlot = slot;
        _resources.BeginFrame(slot);
        _frameConstants.BeginFrame(slot);
        _frameGeometry.BeginFrame(slot);
        for (VulkanGpuFrameSets& sets : _frameSets) {
            sets.BeginFrame(slot);
        }
        _instanceBlocks.clear();
        _storageBlocks.clear();
    }

    void VulkanGpuDevice::AbandonFrame() {
        _recorder.Abandon();
        _bound = {};
    }

    void VulkanGpuDevice::ClosePassAtPresent() {
        if (_recorder.IsPassLeftOpen()) {
            EndPass();
        }
    }

    void VulkanGpuDevice::RecordInto2DPass(PassKey<VulkanRendererBackend>, VkCommandBuffer cmd, VkExtent2D extent, bool newPass, FunctionRef<void()> record) {
        ASSERT(_backend != nullptr && _recorder.GetState() == GpuPassState::Closed);
        _recorder.Enter2DPass(extent.width, extent.height, newPass);
        _cmd = cmd;
        _extent = extent;
        if (newPass) {
            _bound = {};
            SetWholeTarget();
        }
        record();
        _recorder.Leave2DPass();
    }

    bool VulkanGpuDevice::SupportsColorFormat(ColorFormat format) const {
        return _resources.SupportsColorFormat(format);
    }

    void VulkanGpuDevice::BeginPass(const PassDesc& desc) {
        BE_PROFILE_SCOPE("VulkanGpuDevice::BeginPass");
        if (!_recorder.MayBeginPass()) {
            return;
        }
        _backend->Flush();  // the 2D quads gathered before the pass are drawn before it
        if (!_backend->IsFrameOpen({})) {
            _recorder.SkipPass();
            return;
        }
        if (!_recorder.AcceptsPass(desc)) {
            return;
        }
        std::expected<VulkanGpuTarget, StringView> target = _backend->FindGpuTarget({}, desc);
        if (!target) {
            _recorder.Report(GpuFault::Pass, target.error());
            return;
        }

        VulkanGpuPassKey key;
        if (desc.colorAttachment) {
            key.colorFormat = target->renderTarget != nullptr ? target->renderTarget->GetFormat() : _resources.GetColorFormat();
            key.colorLoadOp = target->colorLoadOp;
            key.initialLayout = target->initialLayout;
            key.finalLayout = target->finalLayout;
        }

        VulkanGpuDepthTexture* depth = nullptr;
        if (desc.depth) {
            depth = dynamic_cast<VulkanGpuDepthTexture*>(desc.depth->texture);
            if (depth == nullptr || depth->GetImageView() == VK_NULL_HANDLE) {
                _recorder.Report(GpuFault::Pass, "the depth texture of the pass is not one of this device");
                return;
            }
            if (!desc.colorAttachment) {
                target->extent = {depth->GetWidth(), depth->GetHeight()};
            } else if (!_recorder.AcceptsDepthSize(*depth, target->extent.width, target->extent.height)) {
                return;
            }
            // A texture nothing has written has no content to load, nor the layout a load starts from
            const bool loadsNothing = desc.depth->loadOp == PassLoadOp::Load && !depth->IsWritten(_backend->GetWriteEpoch({}));
            key.depthLoadOp = loadsNothing ? PassLoadOp::Clear : desc.depth->loadOp;
        }

        const VkRenderPass renderPass = _resources.GetRenderPasses().Get(key);
        if (renderPass == VK_NULL_HANDLE) {
            return;
        }
        const VkFramebuffer framebuffer = _resources.GetFramebuffers().Get(renderPass, target->colorView, depth != nullptr ? depth->GetImageView() : VK_NULL_HANDLE, target->extent);
        if (framebuffer == VK_NULL_HANDLE) {
            return;
        }

        // In the order of the attachments
        Array<VkClearValue, 2> clearValues{};
        uint32_t clearValueCount = 0;
        if (desc.colorAttachment) {
            clearValues[clearValueCount++].color = target->clearColor;
        }
        if (depth != nullptr) {
            clearValues[clearValueCount++].depthStencil = {desc.depth->clearValue, 0};
        }

        _backend->BeginGpuTarget({}, *target);

        VkRenderPassBeginInfo beginInfo{};
        beginInfo.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
        beginInfo.renderPass = renderPass;
        beginInfo.framebuffer = framebuffer;
        beginInfo.renderArea = {{0, 0}, target->extent};
        beginInfo.clearValueCount = clearValueCount;
        beginInfo.pClearValues = clearValues.data();
        {
            BE_MEM_TAG(Driver);
            vkCmdBeginRenderPass(target->commandBuffer, &beginInfo, VK_SUBPASS_CONTENTS_INLINE);
        }

        if (depth != nullptr) {
            depth->MarkWritten(_backend->GetWriteEpoch({}));
        }
        _recorder.OpenPass({.width = target->extent.width,
                            .height = target->extent.height,
                            .hasColor = desc.colorAttachment,
                            .colorFormat = target->renderTarget != nullptr ? target->renderTarget->GetColorFormat() : ColorFormat::Output,
                            .target = target->renderTarget,
                            .depth = depth});
        _cmd = target->commandBuffer;
        _extent = target->extent;
        _bound = {};
        SetWholeTarget();
    }

    void VulkanGpuDevice::EndPass() {
        if (!_recorder.EndPass()) {
            return;
        }
        {
            BE_MEM_TAG(Driver);
            vkCmdEndRenderPass(_cmd);
        }
        _bound = {};
        _backend->EndGpuTarget({});
    }

    void VulkanGpuDevice::SetPipeline(IGpuPipeline& pipeline) {
        if (!_recorder.RequirePass("SetPipeline")) {
            return;
        }
        auto* vkPipeline = dynamic_cast<VulkanGpuPipeline*>(&pipeline);
        if (vkPipeline == nullptr || vkPipeline->GetVkPipeline() == VK_NULL_HANDLE) {
            _recorder.Report(GpuFault::Pipeline, "the pipeline is not one of this device");
            return;
        }
        if (!_recorder.BindPipeline(vkPipeline->GetDesc(), vkPipeline->GetTextureSlotCount())) {
            return;
        }
        vkCmdBindPipeline(_cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, vkPipeline->GetVkPipeline());
        if (!_bound.pipeline || !_bound.pipeline->HasSameLayout(*vkPipeline)) {
            _bound.staleFrameSet = true;
            _bound.staleTextures = ~0u;
        }
        _bound.pipeline = IntrusivePtr<VulkanGpuPipeline>(vkPipeline);
    }

    void VulkanGpuDevice::SetVertexBuffer(IGpuBuffer& buffer) {
        if (!_recorder.RequirePass("SetVertexBuffer")) {
            return;
        }
        const auto* vkBuffer = dynamic_cast<const VulkanGpuBuffer*>(&buffer);
        if (vkBuffer == nullptr || vkBuffer->GetVkBuffer() == VK_NULL_HANDLE) {
            _recorder.Report(GpuFault::Buffer, "SetVertexBuffer got no vertex buffer of this device");
            return;
        }
        if (!_recorder.BindVertexBuffer(buffer.GetDesc())) {
            return;
        }
        const VkBuffer handle = vkBuffer->GetVkBuffer();
        const VkDeviceSize offset = 0;
        vkCmdBindVertexBuffers(_cmd, kVulkanVertexBinding, 1, &handle, &offset);
    }

    void VulkanGpuDevice::SetIndexBuffer(IGpuBuffer& buffer, IndexType type) {
        if (!_recorder.RequirePass("SetIndexBuffer")) {
            return;
        }
        const auto* vkBuffer = dynamic_cast<const VulkanGpuBuffer*>(&buffer);
        if (vkBuffer == nullptr || vkBuffer->GetVkBuffer() == VK_NULL_HANDLE) {
            _recorder.Report(GpuFault::Buffer, "SetIndexBuffer got no index buffer of this device");
            return;
        }
        if (!_recorder.BindIndexBuffer(buffer.GetDesc(), type)) {
            return;
        }
        vkCmdBindIndexBuffer(_cmd, vkBuffer->GetVkBuffer(), 0, type == IndexType::Uint16 ? VK_INDEX_TYPE_UINT16 : VK_INDEX_TYPE_UINT32);
    }

    void VulkanGpuDevice::SetFrameGeometry(Span<const std::byte> vertices, Span<const uint32_t> indices) {
        if (!_recorder.RequirePass("SetFrameGeometry") || !_recorder.AcceptsFrameGeometry(vertices.size(), indices.size())) {
            return;
        }
        VulkanGeometryBuffer::Allocation allocation;
        if (!_frameGeometry.Allocate(_frameSlot, vertices.size(), indices.size_bytes(), allocation)) {
            _recorder.GiveUpFrameGeometry();  // logged
            return;
        }
        std::memcpy(allocation.vertices, vertices.data(), vertices.size());
        std::memcpy(allocation.indices, indices.data(), indices.size_bytes());
        vkCmdBindVertexBuffers(_cmd, kVulkanVertexBinding, 1, &allocation.buffer, &allocation.vertexOffset);
        vkCmdBindIndexBuffer(_cmd, allocation.buffer, allocation.indexOffset, VK_INDEX_TYPE_UINT32);
        _recorder.BindFrameGeometry(static_cast<uint32_t>(indices.size()));
        _backend->CountGpuUpload({}, vertices.size() + indices.size_bytes());
    }

    GpuFrameInstances VulkanGpuDevice::AddFrameInstances(Span<const std::byte> bytes, uint32_t stride) {
        if (_backend == nullptr || !_backend->IsFrameOpen({}) || !_recorder.AcceptsInstanceData(bytes.size(), stride)) {
            return {};
        }
        VulkanGeometryBuffer::Allocation allocation;
        if (!_frameGeometry.Allocate(_frameSlot, bytes.size(), 0, allocation)) {
            return {};  // logged
        }
        std::memcpy(allocation.vertices, bytes.data(), bytes.size());
        const GpuFrameInstances handle = _recorder.AddInstanceBlock(static_cast<uint32_t>(bytes.size() / stride), stride);
        _instanceBlocks.push_back({allocation.buffer, allocation.vertexOffset});
        _backend->CountGpuUpload({}, bytes.size());
        return handle;
    }

    void VulkanGpuDevice::SetFrameInstances(const GpuFrameInstances& instances, uint32_t firstInstance) {
        if (!_recorder.RequirePass("SetFrameInstances") || !_recorder.BindFrameInstances(instances, firstInstance) || instances.Empty()) {
            return;
        }
        const InstanceBlock& block = _instanceBlocks[instances.index];
        const VkDeviceSize offset = block.offset + VkDeviceSize{firstInstance} * instances.stride;
        vkCmdBindVertexBuffers(_cmd, kVulkanInstanceBinding, 1, &block.buffer, &offset);
    }

    void VulkanGpuDevice::SetInstanceBuffer(IGpuBuffer& buffer, uint32_t stride, uint32_t firstInstance) {
        if (!_recorder.RequirePass("SetInstanceBuffer")) {
            return;
        }
        const auto* vkBuffer = dynamic_cast<const VulkanGpuBuffer*>(&buffer);
        if (vkBuffer == nullptr || vkBuffer->GetVkBuffer() == VK_NULL_HANDLE) {
            _recorder.Report(GpuFault::Buffer, "SetInstanceBuffer got no vertex buffer of this device");
            return;
        }
        if (!_recorder.BindInstanceBuffer(buffer.GetDesc(), stride, firstInstance)) {
            return;
        }
        const VkBuffer handle = vkBuffer->GetVkBuffer();
        const VkDeviceSize offset = VkDeviceSize{firstInstance} * stride;
        vkCmdBindVertexBuffers(_cmd, kVulkanInstanceBinding, 1, &handle, &offset);
    }

    GpuFrameStorage VulkanGpuDevice::AddFrameStorage(Span<const std::byte> bytes, uint32_t stride) {
        if (_backend == nullptr || !_backend->IsFrameOpen({}) || !_recorder.AcceptsStorageData(bytes.size(), stride)) {
            return {};
        }
        VulkanGeometryBuffer::Allocation allocation;
        if (!_frameGeometry.Allocate(_frameSlot, bytes.size(), 0, allocation, _storageAlignment)) {
            return {};  // logged
        }
        std::memcpy(allocation.vertices, bytes.data(), bytes.size());
        const GpuFrameStorage handle = _recorder.AddStorageBlock(static_cast<uint32_t>(bytes.size() / stride), stride);
        _storageBlocks.push_back({allocation.buffer, allocation.vertexOffset, bytes.size()});
        _backend->CountGpuUpload({}, bytes.size());
        return handle;
    }

    void VulkanGpuDevice::SetFrameStorage(const GpuFrameStorage& storage) {
        if (!_recorder.RequirePass("SetFrameStorage") || !_recorder.BindFrameStorage(storage)) {
            return;
        }
        _bound.staleFrameSet = true;
    }

    void VulkanGpuDevice::SetTexture(uint32_t slot, ITexture& texture, const TextureSampling& sampling) {
        if (!_recorder.RequirePass("SetTexture") || !_recorder.AcceptsSlot(slot)) {
            return;
        }
        auto* vkTexture = dynamic_cast<VulkanTexture*>(&texture);
        if (vkTexture == nullptr || vkTexture->GetDescriptorSet() == VK_NULL_HANDLE) {
            _recorder.Report(GpuFault::Texture, "SetTexture got no loaded texture of this backend");
            return;
        }
        _recorder.BindTexture(slot);
        _bound.textures[slot] = IntrusivePtr<VulkanTexture>(vkTexture);
        _bound.samplings[slot] = {sampling.wrap, ClampAnisotropy(sampling.anisotropy, _maxAnisotropy)};
        _bound.depthTextures[slot] = {};
        _bound.targetTextures[slot] = {};
        _bound.staleTextures |= 1u << slot;
    }

    void VulkanGpuDevice::SetDepthTexture(uint32_t slot, IGpuDepthTexture& texture) {
        if (!_recorder.RequirePass("SetDepthTexture") || !_recorder.AcceptsSlot(slot)) {
            return;
        }
        auto* depth = dynamic_cast<VulkanGpuDepthTexture*>(&texture);
        if (depth == nullptr || depth->GetDescriptorSet() == VK_NULL_HANDLE) {
            _recorder.Report(GpuFault::Texture, "SetDepthTexture got no depth texture of this device");
            return;
        }
        if (!_recorder.BindDepthTexture(slot, *depth, depth->IsWritten(_backend->GetWriteEpoch({})))) {
            return;
        }
        _bound.depthTextures[slot] = IntrusivePtr<VulkanGpuDepthTexture>(depth);
        _bound.textures[slot] = {};
        _bound.targetTextures[slot] = {};
        _bound.staleTextures |= 1u << slot;
    }

    void VulkanGpuDevice::SetTargetTexture(uint32_t slot, IRenderTarget& target) {
        if (!_recorder.RequirePass("SetTargetTexture")) {
            return;
        }
        auto* vkTarget = dynamic_cast<VulkanRenderTarget*>(&target);
        if (vkTarget == nullptr || vkTarget->GetDescriptorSet() == VK_NULL_HANDLE || vkTarget->GetDevice() != _vkDevice) {
            _recorder.Report(GpuFault::Texture, "SetTargetTexture got no render target of this device");
            return;
        }
        if (!_recorder.BindTargetTexture(slot, *vkTarget, vkTarget->IsWritten(_backend->GetWriteEpoch({})))) {
            return;
        }
        _bound.targetTextures[slot] = IntrusivePtr<IRenderTarget>(vkTarget);
        _bound.textures[slot] = {};
        _bound.depthTextures[slot] = {};
        _bound.staleTextures |= 1u << slot;
    }

    void VulkanGpuDevice::SetConstants(ConstantsSlot slot, Span<const std::byte> bytes) {
        if (!_recorder.RequirePass("SetConstants") || !_recorder.AcceptsConstants(slot, bytes.size())) {
            return;
        }
        if (slot == ConstantsSlot::Frame) {
            // The contract asks for the block after every pipeline switch; the one bound serves again while its bytes are the same
            if (bytes.size() == _bound.frameConstantsSize && std::memcmp(bytes.data(), _frameBytes.data(), bytes.size()) == 0) {
                _recorder.SetConstantsBound(slot, true);
                return;
            }
            const Optional<VulkanGpuUniformRing::Block> block = _frameConstants.Write(_frameSlot, bytes);
            _recorder.SetConstantsBound(slot, block.has_value());
            if (block) {
                _bound.frameConstants = *block;
                _bound.frameConstantsSize = bytes.size();
                _bound.staleFrameSet = true;
                std::memcpy(_frameBytes.data(), bytes.data(), bytes.size());
            }
        } else {
            vkCmdPushConstants(_cmd, _bound.pipeline->GetLayout(), kDrawConstantStages, 0, static_cast<uint32_t>(bytes.size()), bytes.data());
            _recorder.SetConstantsBound(slot, true);
        }
    }

    void VulkanGpuDevice::SetViewport(const Rect& rect) {
        if (_recorder.RequirePass("SetViewport")) {
            ApplyViewport(rect);
        }
    }

    void VulkanGpuDevice::SetScissor(const Rect& rect) {
        if (!_recorder.RequirePass("SetScissor")) {
            return;
        }
        const Optional<GpuPixelRect> inside = _recorder.SetScissor(rect);
        if (!inside) {
            return;
        }
        const VkRect2D scissor{{static_cast<int32_t>(inside->x), static_cast<int32_t>(inside->y)}, {inside->width, inside->height}};
        vkCmdSetScissor(_cmd, 0, 1, &scissor);
    }

    void VulkanGpuDevice::SetWholeTarget() {
        const VkRect2D scissor{{0, 0}, _extent};
        vkCmdSetScissor(_cmd, 0, 1, &scissor);
        ApplyViewport(Rect{0.0f, 0.0f, static_cast<float>(_extent.width), static_cast<float>(_extent.height)});
    }

    void VulkanGpuDevice::ApplyViewport(const Rect& rect) {
        const Optional<Rect> inside = _recorder.SetViewport(rect);
        if (!inside) {
            return;  // Vulkan takes no viewport without a width
        }
        // From the bottom edge upwards: Y of the clip space points up, and counter-clockwise stays the front
        const VkViewport viewport{inside->x, inside->y + inside->h, inside->w, -inside->h, 0.0f, 1.0f};
        vkCmdSetViewport(_cmd, 0, 1, &viewport);
    }

    bool VulkanGpuDevice::BindFrameSet() {
        const uint32_t setZero = _bound.pipeline->GetSetZero();
        const bool hasConstants = (setZero & kVulkanSetZeroFrame) != 0;
        const VulkanGpuUniformRing::Block& constants = _bound.frameConstants;
        VkDescriptorSet set = constants.set;
        if (setZero != kVulkanSetZeroFrame) {
            VulkanGpuFrameSets::Key key;
            key.constants = hasConstants ? constants.buffer : VK_NULL_HANDLE;
            if ((setZero & kVulkanSetZeroStorage) != 0) {
                const StorageBlock& block = _storageBlocks[_recorder.GetStorage().index];
                key.storage = block.buffer;
                key.offset = block.offset;
                key.size = block.size;
            }
            if ((setZero & kVulkanSetZeroScreen) != 0) {
                key.screen = GetSlotSet(_bound.pipeline->GetNumberedSlotCount());
            }
            set = _frameSets[setZero].Get(_frameSlot, key);
            if (set == VK_NULL_HANDLE) {
                return false;  // logged
            }
        }
        vkCmdBindDescriptorSets(_cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, _bound.pipeline->GetLayout(), kFrameSet, 1, &set, hasConstants ? 1 : 0, &constants.offset);
        _bound.staleFrameSet = false;
        return true;
    }

    VkDescriptorSet VulkanGpuDevice::GetSlotSet(uint32_t slot) const {
        if (_bound.textures[slot]) {
            return _bound.textures[slot]->FindDescriptorSet(_bound.samplings[slot]);
        }
        if (_bound.depthTextures[slot]) {
            return _bound.depthTextures[slot]->GetDescriptorSet();
        }
        return static_cast<const VulkanRenderTarget*>(_bound.targetTextures[slot].Get())->GetDescriptorSet();
    }

    void VulkanGpuDevice::DrawIndexedInstanced(uint32_t indexCount, uint32_t firstIndex, int32_t vertexOffset, uint32_t instanceCount) {
        if (_recorder.CheckDraw(indexCount, firstIndex, instanceCount) != GpuDrawAnswer::Draw) {
            return;
        }
        const uint32_t textureSlots = _bound.pipeline->GetTextureSlotCount();
        const uint32_t numberedSlots = _bound.pipeline->GetNumberedSlotCount();
        const uint32_t screenBit = numberedSlots < textureSlots ? 1u << numberedSlots : 0;
        if ((_bound.staleTextures & screenBit) != 0) {
            _bound.staleFrameSet = true;
        }
        if (_bound.staleFrameSet && _bound.pipeline->GetSetZero() != 0) {
            if (!BindFrameSet()) {
                return;
            }
            _bound.staleTextures &= ~screenBit;
        }

        for (uint32_t slot = 0; slot < numberedSlots; ++slot) {
            if ((_bound.staleTextures & (1u << slot)) != 0) {
                const VkDescriptorSet set = GetSlotSet(slot);
                vkCmdBindDescriptorSets(_cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, _bound.pipeline->GetLayout(), kFirstTextureSet + slot, 1, &set, 0, nullptr);
                _bound.staleTextures &= ~(1u << slot);
            }
        }
        vkCmdDrawIndexed(_cmd, indexCount, instanceCount, firstIndex, vertexOffset, 0);
        if (_recorder.IsRecording()) {
            _backend->CountGpuDraw({}, textureSlots > 0 ? _bound.textures[0].Get() : nullptr, indexCount / kIndicesPerTriangle, instanceCount);
        }
    }

}  // namespace BECore
