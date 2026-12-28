#include "GpuPassRecorder.h"

#include <BECore/Logger/LogEvent.h>
#include <BECore/Renderer/Gpu/IGpuDepthTexture.h>

namespace BECore {

    void GpuFaultLog::Report(GpuFault fault, StringView reason) {
        const uint32_t bit = 1u << +fault;
        if ((_reported & bit) == 0) {
            _reported |= bit;
            LOG_ERROR("{}: {}; the call is dropped (said once for this kind of fault)", _device, reason);
        }
    }

    void GpuPassRecorder::Stop() {
        _stopped = true;
        BeginFrame();
    }

    void GpuPassRecorder::BeginFrame() {
        Abandon();
        _instanceBlocks.clear();
        _storageBlocks.clear();
        ++_frame;
    }

    void GpuPassRecorder::Abandon() {
        _state = GpuPassState::Closed;
        _bound = {};
    }

    bool GpuPassRecorder::RequirePass(StringView call) {
        if (!_stopped && _state == GpuPassState::Closed) {
            Report(GpuFault::PassOrder, Format("{} outside a pass", call));
        }
        return _state == GpuPassState::Recording || _state == GpuPassState::In2DPass;
    }

    bool GpuPassRecorder::MayBeginPass() {
        if (_state == GpuPassState::Recording) {
            Report(GpuFault::PassOrder, "BeginPass inside a pass");
        }
        return !_stopped && _state == GpuPassState::Closed;
    }

    bool GpuPassRecorder::Passes(const GpuValidation& result, GpuFault fault) {
        if (!result) {
            Report(fault, result.error());
        }
        return result.has_value();
    }

    bool GpuPassRecorder::AcceptsPass(const PassDesc& desc) {
        return Passes(ValidatePassDesc(desc), GpuFault::Pass);
    }

    bool GpuPassRecorder::AcceptsDepthSize(const IGpuDepthTexture& depth, uint32_t width, uint32_t height) {
        return Passes(ValidateDepthSize(depth.GetWidth(), depth.GetHeight(), width, height), GpuFault::Pass);
    }

    void GpuPassRecorder::StartTarget(uint32_t width, uint32_t height) {
        _attachments.width = width;
        _attachments.height = height;
        _viewportEmpty = false;
        _scissorEmpty = false;
        _bound = {};
    }

    void GpuPassRecorder::OpenPass(const GpuPassAttachments& attachments) {
        _state = GpuPassState::Recording;
        _attachments = attachments;
        StartTarget(attachments.width, attachments.height);
    }

    bool GpuPassRecorder::EndPass() {
        if (_state == GpuPassState::Skipped) {
            _state = GpuPassState::Closed;
            return false;
        }
        if (!RequirePass("EndPass")) {
            return false;
        }
        Abandon();
        return true;
    }

    bool GpuPassRecorder::IsPassLeftOpen() {
        if (_state == GpuPassState::Recording) {
            Report(GpuFault::PassOrder, "Present() found a pass still open (BeginPass() without EndPass()), it is ended");
            return true;
        }
        _state = GpuPassState::Closed;
        return false;
    }

    void GpuPassRecorder::Enter2DPass(uint32_t width, uint32_t height, bool newPass) {
        _state = GpuPassState::In2DPass;
        _attachments = {.width = width, .height = height};
        if (newPass) {
            StartTarget(width, height);
        }
    }

    bool GpuPassRecorder::AcceptsInstanceData(size_t byteCount, uint32_t stride) {
        return Passes(ValidateFrameInstances(byteCount, stride), GpuFault::Buffer);
    }

    GpuFrameInstances GpuPassRecorder::AddInstanceBlock(uint32_t count, uint32_t stride) {
        const GpuFrameInstances handle{count, stride, static_cast<uint32_t>(_instanceBlocks.size()), _frame};
        _instanceBlocks.push_back(handle);
        return handle;
    }

    bool GpuPassRecorder::AcceptsStorageData(size_t byteCount, uint32_t stride) {
        return Passes(ValidateFrameStorage(byteCount, stride), GpuFault::Buffer);
    }

    GpuFrameStorage GpuPassRecorder::AddStorageBlock(uint32_t count, uint32_t stride) {
        const GpuFrameStorage handle{count, stride, static_cast<uint32_t>(_storageBlocks.size()), _frame};
        _storageBlocks.push_back(handle);
        return handle;
    }

    bool GpuPassRecorder::BindPipeline(const PipelineDesc& desc, uint32_t textureSlots) {
        if (!Passes(ValidatePipelineInPass(desc, _attachments.hasColor, _attachments.depth != nullptr, _attachments.colorFormat), GpuFault::Pipeline)) {
            return false;
        }
        _bound.pipeline = &desc;
        _bound.textureSlots = textureSlots;
        _bound.constantsSet = {};  // the layouts of two pipelines may differ
        return true;
    }

    bool GpuPassRecorder::BindVertexBuffer(const BufferDesc& desc) {
        if (desc.usage != BufferUsage::Vertex) {
            Report(GpuFault::Buffer, "SetVertexBuffer got no vertex buffer of this device");
            return false;
        }
        _bound.hasVertexBuffer = true;
        return true;
    }

    bool GpuPassRecorder::BindIndexBuffer(const BufferDesc& desc, IndexType type) {
        if (desc.usage != BufferUsage::Index) {
            Report(GpuFault::Buffer, "SetIndexBuffer got no index buffer of this device");
            return false;
        }
        _bound.indexCapacity = desc.size / IndexTypeSize(type);
        return true;
    }

    bool GpuPassRecorder::AcceptsFrameGeometry(size_t vertexBytes, size_t indexCount) {
        return Passes(ValidateFrameGeometry(vertexBytes, indexCount), GpuFault::Buffer);
    }

    void GpuPassRecorder::BindFrameGeometry(uint32_t indexCount) {
        _bound.hasVertexBuffer = true;
        _bound.indexCapacity = indexCount;
    }

    void GpuPassRecorder::GiveUpFrameGeometry() {
        _bound.hasVertexBuffer = false;
        _bound.indexCapacity = 0;
    }

    bool GpuPassRecorder::BindFrameInstances(const GpuFrameInstances& instances, uint32_t firstInstance) {
        if (instances.Empty()) {
            _bound.instances = {};
            return true;
        }
        if (instances.index >= _instanceBlocks.size() || _instanceBlocks[instances.index] != instances) {
            Report(GpuFault::Buffer, "SetFrameInstances got a block this frame did not add");
            return false;
        }
        if (!Passes(ValidateFirstInstance(firstInstance, instances.count), GpuFault::Buffer)) {
            return false;
        }
        _bound.instances = instances;
        _bound.firstInstance = firstInstance;
        return true;
    }

    bool GpuPassRecorder::BindInstanceBuffer(const BufferDesc& desc, uint32_t stride, uint32_t firstInstance) {
        if (!Passes(ValidateInstanceBuffer(desc, stride, firstInstance), GpuFault::Buffer)) {
            return false;
        }
        _bound.instances = {desc.size / stride, stride};
        _bound.firstInstance = firstInstance;
        return true;
    }

    bool GpuPassRecorder::BindFrameStorage(const GpuFrameStorage& storage) {
        if (!storage.Empty() && (storage.index >= _storageBlocks.size() || _storageBlocks[storage.index] != storage)) {
            Report(GpuFault::Buffer, "SetFrameStorage got a block this frame did not add");
            return false;
        }
        _bound.storage = storage;
        return true;
    }

    bool GpuPassRecorder::AcceptsSlot(uint32_t slot) {
        if (slot >= kMaxTextureSlots) {
            Report(GpuFault::Texture, Format("texture slot {} is past the {} slots", slot, kMaxTextureSlots));
            return false;
        }
        return true;
    }

    bool GpuPassRecorder::BindDepthTexture(uint32_t slot, const IGpuDepthTexture& texture, bool written) {
        if (_attachments.depth == &texture) {
            Report(GpuFault::Texture, "SetDepthTexture got the depth attachment of the open pass");
            return false;
        }
        if (!written) {
            Report(GpuFault::Texture, "SetDepthTexture got a depth texture no earlier pass has written");
            return false;
        }
        BindTexture(slot);
        return true;
    }

    bool GpuPassRecorder::BindTargetTexture(uint32_t slot, const IRenderTarget& target, bool written) {
        if (!Passes(ValidateTargetTexture(slot, _attachments.target == &target, written), GpuFault::Texture)) {
            return false;
        }
        BindTexture(slot);
        return true;
    }

    bool GpuPassRecorder::AcceptsConstants(ConstantsSlot slot, size_t byteCount) {
        if (_bound.pipeline == nullptr) {
            Report(GpuFault::Constants, "SetConstants without a pipeline");
            return false;
        }
        return Passes(ValidateConstants(*_bound.pipeline, slot, byteCount), GpuFault::Constants) && byteCount != 0;
    }

    Optional<Rect> GpuPassRecorder::SetViewport(const Rect& rect) {
        const Optional<Rect> inside = ViewportInTarget(rect, _attachments.width, _attachments.height);
        _viewportEmpty = !inside;
        return inside;
    }

    Optional<GpuPixelRect> GpuPassRecorder::SetScissor(const Rect& rect) {
        const Optional<GpuPixelRect> inside = ScissorInTarget(rect, _attachments.width, _attachments.height);
        _scissorEmpty = !inside;
        return inside;
    }

    bool GpuPassRecorder::HasAllInputs() {
        if (!Passes(ValidateConstantsSet(*_bound.pipeline, _bound.constantsSet), GpuFault::Draw) || !Passes(ValidateStorageDraw(*_bound.pipeline, _bound.storage), GpuFault::Draw)) {
            return false;
        }
        for (uint32_t slot = 0; slot < _bound.textureSlots; ++slot) {
            if ((_bound.filledSlots & (1u << slot)) == 0) {
                Report(GpuFault::Draw, Format("DrawIndexed without a texture in slot {}, which the shader reads", slot));
                return false;
            }
        }
        return true;
    }

    GpuDrawAnswer GpuPassRecorder::CheckDraw(uint32_t indexCount, uint32_t firstIndex, uint32_t instanceCount) {
        if (!RequirePass("DrawIndexed")) {
            return GpuDrawAnswer::Dropped;
        }
        if (_bound.pipeline == nullptr) {
            Report(GpuFault::Draw, "DrawIndexed without a pipeline");
            return GpuDrawAnswer::Dropped;
        }
        if (!_bound.hasVertexBuffer || _bound.indexCapacity == 0) {
            Report(GpuFault::Draw, "DrawIndexed without a vertex buffer and an index buffer");
            return GpuDrawAnswer::Dropped;
        }
        if (!HasAllInputs() || !Passes(ValidateIndexRange(indexCount, firstIndex, _bound.indexCapacity), GpuFault::Draw) ||
            !Passes(ValidateInstancedDraw(*_bound.pipeline, _bound.instances, _bound.firstInstance, instanceCount), GpuFault::Draw)) {
            return GpuDrawAnswer::Dropped;
        }
        if (indexCount == 0 || instanceCount == 0 || _viewportEmpty || _scissorEmpty) {
            return GpuDrawAnswer::Nothing;
        }
        return GpuDrawAnswer::Draw;
    }

}  // namespace BECore
