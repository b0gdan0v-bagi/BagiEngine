#include "VulkanGpuDevice.h"

#include <BECore/Logger/LogEvent.h>
#include <BECore/Memory/MemTag.h>
#include <BECore/Renderer/Gpu/GpuValidation.h>
#include <CoreVulkan/Gpu/VulkanGpuBuffer.h>
#include <CoreVulkan/VulkanDevice.h>
#include <CoreVulkan/VulkanRenderTarget.h>
#include <CoreVulkan/VulkanRendererBackend.h>
#include <CoreVulkan/VulkanScissor.h>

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
        _pass = VulkanGpuPassState::Closed;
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
        _pass = VulkanGpuPassState::Closed;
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
        ++_frame;
    }

    void VulkanGpuDevice::AbandonFrame() {
        _pass = VulkanGpuPassState::Closed;
        _bound = {};
    }

    void VulkanGpuDevice::ClosePassAtPresent() {
        if (_pass == VulkanGpuPassState::Recording) {
            Report(VulkanGpuFault::PassOrder, "Present() found a pass still open (BeginPass() without EndPass()), it is ended");
            EndPass();
        }
        _pass = VulkanGpuPassState::Closed;
    }

    void VulkanGpuDevice::RecordInto2DPass(PassKey<VulkanRendererBackend>, VkCommandBuffer cmd, VkExtent2D extent, bool newPass, FunctionRef<void()> record) {
        ASSERT(_backend != nullptr && _pass == VulkanGpuPassState::Closed);
        _pass = VulkanGpuPassState::In2DPass;
        _cmd = cmd;
        _extent = extent;
        _passHasColor = true;
        _passColorFormat = ColorFormat::Output;
        _passTarget = nullptr;
        _passDepth = nullptr;
        if (newPass) {
            _bound = {};
            SetWholeTarget();
        }
        record();
        _pass = VulkanGpuPassState::Closed;
    }

    void VulkanGpuDevice::Report(VulkanGpuFault fault, StringView reason) {
        const uint32_t bit = 1u << +fault;
        if ((_reportedFaults & bit) == 0) {
            _reportedFaults |= bit;
            LOG_ERROR("VulkanGpuDevice: {}; the call is dropped (said once for this kind of fault)", reason);
        }
    }

    bool VulkanGpuDevice::RequirePass(StringView call) {
        if (_backend != nullptr && _pass == VulkanGpuPassState::Closed) {
            Report(VulkanGpuFault::PassOrder, Format("{} outside a pass", call));
        }
        return _pass == VulkanGpuPassState::Recording || _pass == VulkanGpuPassState::In2DPass;
    }

    bool VulkanGpuDevice::SupportsColorFormat(ColorFormat format) const {
        return _resources.SupportsColorFormat(format);
    }

    void VulkanGpuDevice::BeginPass(const PassDesc& desc) {
        BE_PROFILE_SCOPE("VulkanGpuDevice::BeginPass");
        if (_backend == nullptr) {
            return;
        }
        if (_pass != VulkanGpuPassState::Closed) {
            if (_pass == VulkanGpuPassState::Recording) {
                Report(VulkanGpuFault::PassOrder, "BeginPass inside a pass");
            }
            return;
        }
        _backend->Flush();  // the 2D quads gathered before the pass are drawn before it
        if (!_backend->IsFrameOpen({})) {
            _pass = VulkanGpuPassState::Skipped;
            return;
        }
        if (const GpuValidation valid = ValidatePassDesc(desc); !valid) {
            Report(VulkanGpuFault::Pass, valid.error());
            return;
        }
        std::expected<VulkanGpuTarget, StringView> target = _backend->FindGpuTarget({}, desc);
        if (!target) {
            Report(VulkanGpuFault::Pass, target.error());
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
                Report(VulkanGpuFault::Pass, "the depth texture of the pass is not one of this device");
                return;
            }
            if (!desc.colorAttachment) {
                target->extent = {depth->GetWidth(), depth->GetHeight()};
            } else if (const GpuValidation fits = ValidateDepthSize(depth->GetWidth(), depth->GetHeight(), target->extent.width, target->extent.height); !fits) {
                Report(VulkanGpuFault::Pass, fits.error());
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
        _pass = VulkanGpuPassState::Recording;
        _cmd = target->commandBuffer;
        _extent = target->extent;
        _passHasColor = desc.colorAttachment;
        _passColorFormat = target->renderTarget != nullptr ? target->renderTarget->GetColorFormat() : ColorFormat::Output;
        _passTarget = target->renderTarget;
        _passDepth = depth;
        _bound = {};
        SetWholeTarget();
    }

    void VulkanGpuDevice::EndPass() {
        if (_pass == VulkanGpuPassState::Skipped) {
            _pass = VulkanGpuPassState::Closed;
            return;
        }
        if (!RequirePass("EndPass")) {
            return;
        }
        {
            BE_MEM_TAG(Driver);
            vkCmdEndRenderPass(_cmd);
        }
        _pass = VulkanGpuPassState::Closed;
        _bound = {};
        _backend->EndGpuTarget({});
    }

    void VulkanGpuDevice::SetPipeline(IGpuPipeline& pipeline) {
        if (!RequirePass("SetPipeline")) {
            return;
        }
        auto* vkPipeline = dynamic_cast<VulkanGpuPipeline*>(&pipeline);
        if (vkPipeline == nullptr || vkPipeline->GetVkPipeline() == VK_NULL_HANDLE) {
            Report(VulkanGpuFault::Pipeline, "the pipeline is not one of this device");
            return;
        }
        if (const GpuValidation fits = ValidatePipelineInPass(vkPipeline->GetDesc(), _passHasColor, _passDepth != nullptr, _passColorFormat); !fits) {
            Report(VulkanGpuFault::Pipeline, fits.error());
            return;
        }
        vkCmdBindPipeline(_cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, vkPipeline->GetVkPipeline());
        _bound.pipeline = IntrusivePtr<VulkanGpuPipeline>(vkPipeline);
        _bound.constantsSet = {};  // the layouts of two pipelines may differ
        _bound.staleFrameSet = true;
        _bound.staleTextures = ~0u;
    }

    void VulkanGpuDevice::SetVertexBuffer(IGpuBuffer& buffer) {
        if (!RequirePass("SetVertexBuffer")) {
            return;
        }
        const auto* vkBuffer = dynamic_cast<const VulkanGpuBuffer*>(&buffer);
        if (vkBuffer == nullptr || vkBuffer->GetVkBuffer() == VK_NULL_HANDLE || buffer.GetDesc().usage != BufferUsage::Vertex) {
            Report(VulkanGpuFault::Buffer, "SetVertexBuffer got no vertex buffer of this device");
            return;
        }
        const VkBuffer handle = vkBuffer->GetVkBuffer();
        const VkDeviceSize offset = 0;
        vkCmdBindVertexBuffers(_cmd, kVulkanVertexBinding, 1, &handle, &offset);
        _bound.hasVertexBuffer = true;
    }

    void VulkanGpuDevice::SetIndexBuffer(IGpuBuffer& buffer, IndexType type) {
        if (!RequirePass("SetIndexBuffer")) {
            return;
        }
        const auto* vkBuffer = dynamic_cast<const VulkanGpuBuffer*>(&buffer);
        if (vkBuffer == nullptr || vkBuffer->GetVkBuffer() == VK_NULL_HANDLE || buffer.GetDesc().usage != BufferUsage::Index) {
            Report(VulkanGpuFault::Buffer, "SetIndexBuffer got no index buffer of this device");
            return;
        }
        vkCmdBindIndexBuffer(_cmd, vkBuffer->GetVkBuffer(), 0, type == IndexType::Uint16 ? VK_INDEX_TYPE_UINT16 : VK_INDEX_TYPE_UINT32);
        _bound.indexCapacity = buffer.GetDesc().size / IndexTypeSize(type);
    }

    void VulkanGpuDevice::SetFrameGeometry(Span<const std::byte> vertices, Span<const uint32_t> indices) {
        if (!RequirePass("SetFrameGeometry")) {
            return;
        }
        if (const GpuValidation valid = ValidateFrameGeometry(vertices.size(), indices.size()); !valid) {
            Report(VulkanGpuFault::Buffer, valid.error());
            return;
        }
        VulkanGeometryBuffer::Allocation allocation;
        if (!_frameGeometry.Allocate(_frameSlot, vertices.size(), indices.size_bytes(), allocation)) {
            // Logged. A draw that follows is dropped, not made of the geometry bound before
            _bound.hasVertexBuffer = false;
            _bound.indexCapacity = 0;
            return;
        }
        std::memcpy(allocation.vertices, vertices.data(), vertices.size());
        std::memcpy(allocation.indices, indices.data(), indices.size_bytes());
        vkCmdBindVertexBuffers(_cmd, kVulkanVertexBinding, 1, &allocation.buffer, &allocation.vertexOffset);
        vkCmdBindIndexBuffer(_cmd, allocation.buffer, allocation.indexOffset, VK_INDEX_TYPE_UINT32);
        _bound.hasVertexBuffer = true;
        _bound.indexCapacity = static_cast<uint32_t>(indices.size());
        _backend->CountGpuUpload({}, vertices.size() + indices.size_bytes());
    }

    GpuFrameInstances VulkanGpuDevice::AddFrameInstances(Span<const std::byte> bytes, uint32_t stride) {
        if (_backend == nullptr || !_backend->IsFrameOpen({})) {
            return {};
        }
        if (const GpuValidation valid = ValidateFrameInstances(bytes.size(), stride); !valid) {
            Report(VulkanGpuFault::Buffer, valid.error());
            return {};
        }
        VulkanGeometryBuffer::Allocation allocation;
        if (!_frameGeometry.Allocate(_frameSlot, bytes.size(), 0, allocation)) {
            return {};  // logged
        }
        std::memcpy(allocation.vertices, bytes.data(), bytes.size());
        const GpuFrameInstances handle{static_cast<uint32_t>(bytes.size() / stride), stride, static_cast<uint32_t>(_instanceBlocks.size()), _frame};
        _instanceBlocks.push_back({handle, allocation.buffer, allocation.vertexOffset});
        _backend->CountGpuUpload({}, bytes.size());
        return handle;
    }

    void VulkanGpuDevice::SetFrameInstances(const GpuFrameInstances& instances, uint32_t firstInstance) {
        if (!RequirePass("SetFrameInstances")) {
            return;
        }
        if (instances.Empty()) {
            _bound.instances = {};
            return;
        }
        if (instances.index >= _instanceBlocks.size() || _instanceBlocks[instances.index].handle != instances) {
            Report(VulkanGpuFault::Buffer, "SetFrameInstances got a block this frame did not add");
            return;
        }
        if (const GpuValidation inside = ValidateFirstInstance(firstInstance, instances.count); !inside) {
            Report(VulkanGpuFault::Buffer, inside.error());
            return;
        }
        const InstanceBlock& block = _instanceBlocks[instances.index];
        const VkDeviceSize offset = block.offset + VkDeviceSize{firstInstance} * instances.stride;
        vkCmdBindVertexBuffers(_cmd, kVulkanInstanceBinding, 1, &block.buffer, &offset);
        _bound.instances = instances;
        _bound.firstInstance = firstInstance;
    }

    void VulkanGpuDevice::SetInstanceBuffer(IGpuBuffer& buffer, uint32_t stride, uint32_t firstInstance) {
        if (!RequirePass("SetInstanceBuffer")) {
            return;
        }
        const auto* vkBuffer = dynamic_cast<const VulkanGpuBuffer*>(&buffer);
        if (vkBuffer == nullptr || vkBuffer->GetVkBuffer() == VK_NULL_HANDLE) {
            Report(VulkanGpuFault::Buffer, "SetInstanceBuffer got no vertex buffer of this device");
            return;
        }
        if (const GpuValidation valid = ValidateInstanceBuffer(buffer.GetDesc(), stride, firstInstance); !valid) {
            Report(VulkanGpuFault::Buffer, valid.error());
            return;
        }
        const VkBuffer handle = vkBuffer->GetVkBuffer();
        const VkDeviceSize offset = VkDeviceSize{firstInstance} * stride;
        vkCmdBindVertexBuffers(_cmd, kVulkanInstanceBinding, 1, &handle, &offset);
        _bound.instances = {buffer.GetDesc().size / stride, stride};
        _bound.firstInstance = firstInstance;
    }

    GpuFrameStorage VulkanGpuDevice::AddFrameStorage(Span<const std::byte> bytes, uint32_t stride) {
        if (_backend == nullptr || !_backend->IsFrameOpen({})) {
            return {};
        }
        if (const GpuValidation valid = ValidateFrameStorage(bytes.size(), stride); !valid) {
            Report(VulkanGpuFault::Buffer, valid.error());
            return {};
        }
        VulkanGeometryBuffer::Allocation allocation;
        if (!_frameGeometry.Allocate(_frameSlot, bytes.size(), 0, allocation, _storageAlignment)) {
            return {};  // logged
        }
        std::memcpy(allocation.vertices, bytes.data(), bytes.size());
        const GpuFrameStorage handle{static_cast<uint32_t>(bytes.size() / stride), stride, static_cast<uint32_t>(_storageBlocks.size()), _frame};
        _storageBlocks.push_back({handle, allocation.buffer, allocation.vertexOffset, bytes.size()});
        _backend->CountGpuUpload({}, bytes.size());
        return handle;
    }

    void VulkanGpuDevice::SetFrameStorage(const GpuFrameStorage& storage) {
        if (!RequirePass("SetFrameStorage")) {
            return;
        }
        if (!storage.Empty() && (storage.index >= _storageBlocks.size() || _storageBlocks[storage.index].handle != storage)) {
            Report(VulkanGpuFault::Buffer, "SetFrameStorage got a block this frame did not add");
            return;
        }
        _bound.storage = storage;
        _bound.staleFrameSet = true;
    }

    void VulkanGpuDevice::SetTexture(uint32_t slot, ITexture& texture, const TextureSampling& sampling) {
        if (!RequirePass("SetTexture")) {
            return;
        }
        if (slot >= kMaxTextureSlots) {
            Report(VulkanGpuFault::Texture, Format("texture slot {} is past the {} slots", slot, kMaxTextureSlots));
            return;
        }
        auto* vkTexture = dynamic_cast<VulkanTexture*>(&texture);
        if (vkTexture == nullptr || vkTexture->GetDescriptorSet() == VK_NULL_HANDLE) {
            Report(VulkanGpuFault::Texture, "SetTexture got no loaded texture of this backend");
            return;
        }
        _bound.textures[slot] = IntrusivePtr<VulkanTexture>(vkTexture);
        _bound.samplings[slot] = {sampling.wrap, ClampAnisotropy(sampling.anisotropy, _maxAnisotropy)};
        _bound.depthTextures[slot] = {};
        _bound.targetTextures[slot] = {};
        _bound.staleTextures |= 1u << slot;
    }

    void VulkanGpuDevice::SetDepthTexture(uint32_t slot, IGpuDepthTexture& texture) {
        if (!RequirePass("SetDepthTexture")) {
            return;
        }
        if (slot >= kMaxTextureSlots) {
            Report(VulkanGpuFault::Texture, Format("texture slot {} is past the {} slots", slot, kMaxTextureSlots));
            return;
        }
        auto* depth = dynamic_cast<VulkanGpuDepthTexture*>(&texture);
        if (depth == nullptr || depth->GetDescriptorSet() == VK_NULL_HANDLE) {
            Report(VulkanGpuFault::Texture, "SetDepthTexture got no depth texture of this device");
            return;
        }
        if (_passDepth == depth) {
            Report(VulkanGpuFault::Texture, "SetDepthTexture got the depth attachment of the open pass");
            return;
        }
        if (!depth->IsWritten(_backend->GetWriteEpoch({}))) {
            Report(VulkanGpuFault::Texture, "SetDepthTexture got a depth texture no earlier pass has written");
            return;
        }
        _bound.depthTextures[slot] = IntrusivePtr<VulkanGpuDepthTexture>(depth);
        _bound.textures[slot] = {};
        _bound.targetTextures[slot] = {};
        _bound.staleTextures |= 1u << slot;
    }

    void VulkanGpuDevice::SetTargetTexture(uint32_t slot, IRenderTarget& target) {
        if (!RequirePass("SetTargetTexture")) {
            return;
        }
        auto* vkTarget = dynamic_cast<VulkanRenderTarget*>(&target);
        if (vkTarget == nullptr || vkTarget->GetDescriptorSet() == VK_NULL_HANDLE || vkTarget->GetDevice() != _vkDevice) {
            Report(VulkanGpuFault::Texture, "SetTargetTexture got no render target of this device");
            return;
        }
        if (const GpuValidation valid = ValidateTargetTexture(slot, _passTarget == vkTarget, vkTarget->IsWritten(_backend->GetWriteEpoch({}))); !valid) {
            Report(VulkanGpuFault::Texture, valid.error());
            return;
        }
        _bound.targetTextures[slot] = IntrusivePtr<IRenderTarget>(vkTarget);
        _bound.textures[slot] = {};
        _bound.depthTextures[slot] = {};
        _bound.staleTextures |= 1u << slot;
    }

    void VulkanGpuDevice::SetConstants(ConstantsSlot slot, Span<const std::byte> bytes) {
        if (!RequirePass("SetConstants")) {
            return;
        }
        if (!_bound.pipeline) {
            Report(VulkanGpuFault::Constants, "SetConstants without a pipeline");
            return;
        }
        if (const GpuValidation valid = ValidateConstants(_bound.pipeline->GetDesc(), slot, bytes.size()); !valid) {
            Report(VulkanGpuFault::Constants, valid.error());
            return;
        }
        if (bytes.empty()) {
            return;  // the pipeline declares no such block
        }
        if (slot == ConstantsSlot::Frame) {
            const Optional<VulkanGpuUniformRing::Block> block = _frameConstants.Write(_frameSlot, bytes);
            if (!block) {
                return;
            }
            _bound.frameConstants = *block;
            _bound.staleFrameSet = true;
        } else {
            vkCmdPushConstants(_cmd, _bound.pipeline->GetLayout(), kDrawConstantStages, 0, static_cast<uint32_t>(bytes.size()), bytes.data());
        }
        _bound.constantsSet[+slot] = true;
    }

    void VulkanGpuDevice::SetViewport(const Rect& rect) {
        if (RequirePass("SetViewport")) {
            ApplyViewport(rect);
        }
    }

    void VulkanGpuDevice::SetScissor(const Rect& rect) {
        if (!RequirePass("SetScissor")) {
            return;
        }
        // Nothing left of it is a scissor of no pixels
        const VkRect2D scissor = ScissorWithin(rect, _extent).value_or(VkRect2D{});
        vkCmdSetScissor(_cmd, 0, 1, &scissor);
    }

    void VulkanGpuDevice::SetWholeTarget() {
        const VkRect2D scissor{{0, 0}, _extent};
        vkCmdSetScissor(_cmd, 0, 1, &scissor);
        ApplyViewport(Rect{0.0f, 0.0f, static_cast<float>(_extent.width), static_cast<float>(_extent.height)});
    }

    void VulkanGpuDevice::ApplyViewport(const Rect& rect) {
        const Optional<Rect> inside = ViewportInTarget(rect, _extent.width, _extent.height);
        _viewportEmpty = !inside;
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
                const StorageBlock& block = _storageBlocks[_bound.storage.index];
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

    bool VulkanGpuDevice::HasAllInputs() {
        if (const GpuValidation set = ValidateConstantsSet(_bound.pipeline->GetDesc(), _bound.constantsSet); !set) {
            Report(VulkanGpuFault::Draw, set.error());
            return false;
        }
        if (const GpuValidation storage = ValidateStorageDraw(_bound.pipeline->GetDesc(), _bound.storage); !storage) {
            Report(VulkanGpuFault::Draw, storage.error());
            return false;
        }
        for (uint32_t slot = 0; slot < _bound.pipeline->GetTextureSlotCount(); ++slot) {
            if (!_bound.textures[slot] && !_bound.depthTextures[slot] && !_bound.targetTextures[slot]) {
                Report(VulkanGpuFault::Draw, Format("DrawIndexed without a texture in slot {}, which the shader reads", slot));
                return false;
            }
        }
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
        if (!RequirePass("DrawIndexed")) {
            return;
        }
        if (!_bound.pipeline) {
            Report(VulkanGpuFault::Draw, "DrawIndexed without a pipeline");
            return;
        }
        if (!_bound.hasVertexBuffer || _bound.indexCapacity == 0) {
            Report(VulkanGpuFault::Draw, "DrawIndexed without a vertex buffer and an index buffer");
            return;
        }
        if (!HasAllInputs()) {
            return;
        }
        if (const GpuValidation inside = ValidateIndexRange(indexCount, firstIndex, _bound.indexCapacity); !inside) {
            Report(VulkanGpuFault::Draw, inside.error());
            return;
        }
        if (const GpuValidation fits = ValidateInstancedDraw(_bound.pipeline->GetDesc(), _bound.instances, _bound.firstInstance, instanceCount); !fits) {
            Report(VulkanGpuFault::Draw, fits.error());
            return;
        }
        if (indexCount == 0 || instanceCount == 0 || _viewportEmpty) {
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
        if (_pass == VulkanGpuPassState::Recording) {
            _backend->CountGpuDraw({}, textureSlots > 0 ? _bound.textures[0].Get() : nullptr, indexCount / kIndicesPerTriangle, instanceCount);
        }
    }

}  // namespace BECore
