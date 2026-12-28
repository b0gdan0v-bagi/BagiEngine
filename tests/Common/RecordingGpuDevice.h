#pragma once

#include <BECore/Format/Format.h>
#include <BECore/Math/Rect.h>
#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/RefCounted/New.h>
#include <BECore/Renderer/Gpu/GpuValidation.h>
#include <BECore/Renderer/Gpu/IGpuDevice.h>
#include <BECore/Renderer/IRenderTarget.h>
#include <BECore/Renderer/ITexture.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <BECore/Utils/MoveOnlyFunction.h>
#include <Common/RecordedRenderTarget.h>
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <expected>
#include <utility>

namespace BECore::Tests {

    class RecordedGpuBuffer : public IGpuBuffer {
    public:
        RecordedGpuBuffer(const BufferDesc& desc, Span<const std::byte> initial, IntrusivePtr<LiveCounts> live = {})
            : _desc(desc), _bytes(desc.size, std::byte{0}), _live(std::move(live), LiveKind::Buffer, desc.size) {
            std::copy(initial.begin(), initial.end(), _bytes.begin());
        }

        const BufferDesc& GetDesc() const override {
            return _desc;
        }
        /// The content: @p desc.size bytes, the initial data first
        const Vector<std::byte>& GetBytes() const {
            return _bytes;
        }

    private:
        BufferDesc _desc;
        Vector<std::byte> _bytes;
        LiveEntry _live;
    };

    class RecordedGpuPipeline : public IGpuPipeline {
    public:
        explicit RecordedGpuPipeline(const PipelineDesc& desc) : _desc(desc) {}

        const PipelineDesc& GetDesc() const override {
            return _desc;
        }

    private:
        PipelineDesc _desc;
    };

    class RecordedGpuDepthTexture : public IGpuDepthTexture {
    public:
        RecordedGpuDepthTexture(uint32_t width, uint32_t height, IntrusivePtr<LiveCounts> live = {})
            : _width(width), _height(height), _live(std::move(live), LiveKind::DepthTexture, uint64_t{width} * height * sizeof(float)) {}

        uint32_t GetWidth() const override {
            return _width;
        }
        uint32_t GetHeight() const override {
            return _height;
        }
        DepthFormat GetFormat() const override {
            return DepthFormat::Depth32Float;
        }
        /// A recorded pass had it as its depth attachment
        bool IsWritten() const {
            return _written;
        }
        void MarkWritten() {
            _written = true;
        }

    private:
        bool _written = false;
        uint32_t _width = 0;
        uint32_t _height = 0;
        LiveEntry _live;
    };

    /// DrawIndexed is a draw of any instance count
    CORE_ENUM(GpuCommandKind, uint8_t, BeginPass, EndPass, SetPipeline, SetVertexBuffer, SetIndexBuffer, SetFrameGeometry, SetTexture, SetDepthTexture, SetTargetTexture, SetConstants, SetViewport,
              SetScissor, DrawIndexed, AddFrameInstances, SetFrameInstances, AddFrameStorage, SetFrameStorage, SetInstanceBuffer)

    /// One call of AddFrameInstances() or AddFrameStorage(), or of the recording part of IGpuDevice; only the fields of its kind are set
    struct GpuCommand {
        GpuCommandKind kind = GpuCommandKind::BeginPass;
        PassDesc pass;                                       ///< BeginPass
        const IGpuPipeline* pipeline = nullptr;              ///< SetPipeline
        const IGpuBuffer* buffer = nullptr;                  ///< SetVertexBuffer, SetIndexBuffer, SetInstanceBuffer
        IndexType indexType = IndexType::Uint32;             ///< SetIndexBuffer
        Vector<std::byte> frameVertices;                     ///< SetFrameGeometry
        Vector<uint32_t> frameIndices;                       ///< SetFrameGeometry
        uint32_t textureSlot = 0;                            ///< SetTexture, SetDepthTexture, SetTargetTexture
        const ITexture* texture = nullptr;                   ///< SetTexture
        TextureSampling sampling;                            ///< SetTexture, as it was asked for
        const IGpuDepthTexture* depthTexture = nullptr;      ///< SetDepthTexture
        const IRenderTarget* targetTexture = nullptr;        ///< SetTargetTexture
        ConstantsSlot constantsSlot = ConstantsSlot::Frame;  ///< SetConstants
        Vector<std::byte> constants;                         ///< SetConstants: the bytes as they were passed
        Rect rect;                                           ///< SetViewport, SetScissor
        uint32_t indexCount = 0;                             ///< DrawIndexed
        uint32_t firstIndex = 0;                             ///< DrawIndexed
        int32_t vertexOffset = 0;                            ///< DrawIndexed
        uint32_t instanceCount = 0;                          ///< DrawIndexed
        GpuFrameInstances instances;                         ///< AddFrameInstances, SetFrameInstances; SetInstanceBuffer: the count and the stride
        uint32_t firstInstance = 0;                          ///< SetFrameInstances, SetInstanceBuffer
        GpuFrameStorage storage;                             ///< AddFrameStorage, SetFrameStorage
    };

    /// A DrawIndexed() with the state it saw: what a test of a renderer wants to read without replaying the commands
    struct RecordedDraw {
        const IGpuPipeline* pipeline = nullptr;
        const IGpuBuffer* vertexBuffer = nullptr;  ///< null when the vertices are frame geometry
        const IGpuBuffer* indexBuffer = nullptr;   ///< null when the indices are frame geometry
        IndexType indexType = IndexType::Uint32;
        Vector<std::byte> frameVertices;                          ///< the vertices of SetFrameGeometry(), empty with a vertex buffer
        Vector<uint32_t> frameIndices;                            ///< the indices of SetFrameGeometry(), empty with an index buffer
        Array<Vector<std::byte>, kConstantsSlotCount> constants;  ///< by ConstantsSlot, the last block set (empty when none)
        Array<const ITexture*, kMaxTextureSlots> textures{};      ///< null where a depth texture or a target holds the slot
        Array<const IGpuDepthTexture*, kMaxTextureSlots> depthTextures{};
        Array<const IRenderTarget*, kMaxTextureSlots> targetTextures{};
        Array<TextureSampling, kMaxTextureSlots> samplings{};  ///< of the textures as they were asked for; default in the other slots
        Rect viewport;                                         ///< as set in the pass; empty when none was (the whole target)
        Rect scissor;
        uint32_t indexCount = 0;
        uint32_t firstIndex = 0;
        int32_t vertexOffset = 0;
        uint32_t instanceCount = 0;
        GpuFrameInstances instances;                 ///< what was bound at the draw, block or buffer, empty when neither was
        const IGpuBuffer* instanceBuffer = nullptr;  ///< of SetInstanceBuffer(), null over a frame block
        uint32_t firstInstance = 0;                  ///< of the bind the draw saw
        Vector<std::byte> instanceBytes;             ///< what the draw read: instanceCount strides from the first instance, empty without an instance layout
        GpuFrameStorage storage;                     ///< the storage block bound at the draw, empty when none was
        Vector<std::byte> storageBytes;              ///< the whole block, empty when the pipeline reads no storage

        /// The instance @p index of the draw read back as a @p T (zero past the last)
        template <typename T>
        [[nodiscard]] T InstanceAs(uint32_t index) const {
            T value{};
            const size_t offset = size_t{index} * instances.stride;
            if (offset < instanceBytes.size()) {
                std::memcpy(&value, instanceBytes.data() + offset, std::min<size_t>(instances.stride, sizeof(T)));
            }
            return value;
        }

        /// The bytes of @p slot read back as a @p T (what is missing stays zero when the block is shorter)
        template <typename T>
        [[nodiscard]] T ConstantsAs(ConstantsSlot slot) const {
            T value{};
            const Vector<std::byte>& bytes = constants[static_cast<size_t>(slot)];
            if (!bytes.empty()) {  // an unset slot has no data pointer, and memcpy from null is undefined even for no bytes
                std::memcpy(&value, bytes.data(), std::min(bytes.size(), sizeof(T)));
            }
            return value;
        }
    };

    /**
     * @brief An IGpuDevice that draws nothing and records what it was asked to do. Needs no GPU, so the renderer above it is tested anywhere.
     *
     * Keeps the commands in order, a RecordedDraw per draw (the state at the call), the content of the buffers, and counters of what it made. A
     * frame lasts until NewFrame(), which a test of the instance blocks calls. It applies the shared rules of GpuValidation.h and the order rules of a pass; a call that breaks one is not recorded and
     * its reason is appended to `errors`, so a test asserts on it.
     */
    class RecordingGpuDevice : public IGpuDevice {
    public:
        /// The buffers and depth textures made here that still exist
        [[nodiscard]] const LiveCounts& GetLive() const {
            return *_live;
        }

        IntrusivePtr<IGpuBuffer> CreateBuffer(const BufferDesc& desc, Span<const std::byte> initial) override {
            if (desc.size == 0 || initial.size() > desc.size) {
                Fail(Format("a buffer of {} bytes cannot hold {} bytes of initial data", desc.size, initial.size()));
                return {};
            }
            ++buffersCreated;
            return New<RecordedGpuBuffer>(desc, initial, _live);
        }

        std::expected<IntrusivePtr<IGpuPipeline>, String> CreatePipeline(const PipelineDesc& desc) override {
            if (GpuValidation valid = ValidatePipelineDesc(desc); !valid) {
                return std::unexpected(valid.error());
            }
            if (!SupportsColorFormat(desc.colorFormat)) {
                return std::unexpected(Format("the device has no color format {}", EnumUtils<ColorFormat>::ToString(desc.colorFormat)));
            }
            if (refusePipeline && refusePipeline(desc)) {
                ++pipelinesRefused;
                return std::unexpected(String("refused by the test"));
            }
            ++pipelinesCreated;
            return IntrusivePtr<IGpuPipeline>(New<RecordedGpuPipeline>(desc));
        }

        bool SupportsColorFormat(ColorFormat format) const override {
            return format == ColorFormat::Output || (format == ColorFormat::Rgba16Float && supportsRgba16Float);
        }

        uint32_t GetMaxAnisotropy() const override {
            return maxAnisotropy;
        }

        IntrusivePtr<IGpuDepthTexture> CreateDepthTexture(uint32_t width, uint32_t height) override {
            if (width == 0 || height == 0) {
                Fail("a depth texture needs a size");
                return {};
            }
            ++depthTexturesCreated;
            return New<RecordedGpuDepthTexture>(width, height, _live);
        }

        GpuFrameInstances AddFrameInstances(Span<const std::byte> bytes, uint32_t stride) override {
            if (GpuValidation valid = ValidateFrameInstances(bytes.size(), stride); !valid) {
                Fail(valid.error());
                return {};
            }
            const GpuFrameInstances handle{static_cast<uint32_t>(bytes.size() / stride), stride, static_cast<uint32_t>(_instanceBlocks.size()), _frame};
            _instanceBlocks.push_back({handle, {bytes.begin(), bytes.end()}});
            GpuCommand command;
            command.kind = GpuCommandKind::AddFrameInstances;
            command.instances = handle;
            commands.push_back(std::move(command));
            return handle;
        }

        GpuFrameStorage AddFrameStorage(Span<const std::byte> bytes, uint32_t stride) override {
            if (GpuValidation valid = ValidateFrameStorage(bytes.size(), stride); !valid) {
                Fail(valid.error());
                return {};
            }
            const GpuFrameStorage handle{static_cast<uint32_t>(bytes.size() / stride), stride, static_cast<uint32_t>(_storageBlocks.size()), _frame};
            _storageBlocks.push_back({handle, {bytes.begin(), bytes.end()}});
            GpuCommand command;
            command.kind = GpuCommandKind::AddFrameStorage;
            command.storage = handle;
            commands.push_back(std::move(command));
            return handle;
        }

        /// What a backend does in BeginFrame(): the blocks of the frame before name nothing any more
        void NewFrame() {
            _storageBlocks.clear();
            _instanceBlocks.clear();
            ++_frame;
        }

        void BeginPass(const PassDesc& desc) override {
            if (_passOpen) {
                Fail("BeginPass inside a pass");
                return;
            }
            if (GpuValidation valid = ValidatePassDesc(desc); !valid) {
                Fail(valid.error());
                return;
            }
            _passOpen = true;
            _state = {};
            _passDesc = desc;
            if (desc.target != nullptr) {
                _writtenTargets.push_back(desc.target);
            }
            if (desc.depth) {
                if (auto* depth = dynamic_cast<RecordedGpuDepthTexture*>(desc.depth->texture)) {
                    depth->MarkWritten();
                }
            }
            GpuCommand command;
            command.kind = GpuCommandKind::BeginPass;
            command.pass = desc;
            commands.push_back(std::move(command));
        }

        void EndPass() override {
            if (!RequirePass("EndPass")) {
                return;
            }
            _passOpen = false;
            GpuCommand command;
            command.kind = GpuCommandKind::EndPass;
            commands.push_back(std::move(command));
        }

        void SetPipeline(IGpuPipeline& pipeline) override {
            if (!RequirePass("SetPipeline")) {
                return;
            }
            const ColorFormat passFormat = _passDesc.target != nullptr ? _passDesc.target->GetColorFormat() : ColorFormat::Output;
            if (GpuValidation fits = ValidatePipelineInPass(pipeline.GetDesc(), _passDesc.colorAttachment, _passDesc.depth.has_value(), passFormat); !fits) {
                Fail(fits.error());
                return;
            }
            _state.pipeline = &pipeline;
            _state.constants = {};  // the layouts of two pipelines may differ
            _state.constantsSet = {};
            GpuCommand command;
            command.kind = GpuCommandKind::SetPipeline;
            command.pipeline = &pipeline;
            commands.push_back(std::move(command));
        }

        void SetVertexBuffer(IGpuBuffer& buffer) override {
            if (!RequirePass("SetVertexBuffer")) {
                return;
            }
            if (buffer.GetDesc().usage != BufferUsage::Vertex) {
                Fail("SetVertexBuffer got a buffer that is not a vertex buffer");
                return;
            }
            _state.vertexBuffer = &buffer;
            _state.frameVertices.clear();
            GpuCommand command;
            command.kind = GpuCommandKind::SetVertexBuffer;
            command.buffer = &buffer;
            commands.push_back(std::move(command));
        }

        void SetIndexBuffer(IGpuBuffer& buffer, IndexType type) override {
            if (!RequirePass("SetIndexBuffer")) {
                return;
            }
            if (buffer.GetDesc().usage != BufferUsage::Index) {
                Fail("SetIndexBuffer got a buffer that is not an index buffer");
                return;
            }
            _state.indexBuffer = &buffer;
            _state.indexType = type;
            _state.frameIndices.clear();
            GpuCommand command;
            command.kind = GpuCommandKind::SetIndexBuffer;
            command.buffer = &buffer;
            command.indexType = type;
            commands.push_back(std::move(command));
        }

        void SetFrameGeometry(Span<const std::byte> vertices, Span<const uint32_t> indices) override {
            if (!RequirePass("SetFrameGeometry")) {
                return;
            }
            if (GpuValidation valid = ValidateFrameGeometry(vertices.size(), indices.size()); !valid) {
                Fail(valid.error());
                return;
            }
            _state.vertexBuffer = nullptr;
            _state.indexBuffer = nullptr;
            _state.indexType = IndexType::Uint32;
            _state.frameVertices.assign(vertices.begin(), vertices.end());
            _state.frameIndices.assign(indices.begin(), indices.end());
            GpuCommand command;
            command.kind = GpuCommandKind::SetFrameGeometry;
            command.frameVertices = _state.frameVertices;
            command.frameIndices = _state.frameIndices;
            commands.push_back(std::move(command));
        }

        void SetFrameInstances(const GpuFrameInstances& instances, uint32_t firstInstance) override {
            if (!RequirePass("SetFrameInstances")) {
                return;
            }
            if (!instances.Empty()) {
                if (instances.index >= _instanceBlocks.size() || _instanceBlocks[instances.index].handle != instances) {
                    Fail("SetFrameInstances got a block this frame did not add");
                    return;
                }
                if (GpuValidation inside = ValidateFirstInstance(firstInstance, instances.count); !inside) {
                    Fail(inside.error());
                    return;
                }
            }
            _state.instances = instances;
            _state.instanceBuffer = {};
            _state.firstInstance = firstInstance;
            GpuCommand command;
            command.kind = GpuCommandKind::SetFrameInstances;
            command.instances = instances;
            command.firstInstance = firstInstance;
            commands.push_back(std::move(command));
        }

        void SetInstanceBuffer(IGpuBuffer& buffer, uint32_t stride, uint32_t firstInstance) override {
            if (!RequirePass("SetInstanceBuffer")) {
                return;
            }
            if (dynamic_cast<const RecordedGpuBuffer*>(&buffer) == nullptr) {
                Fail("SetInstanceBuffer got no vertex buffer of this device");
                return;
            }
            if (GpuValidation valid = ValidateInstanceBuffer(buffer.GetDesc(), stride, firstInstance); !valid) {
                Fail(valid.error());
                return;
            }
            _state.instances = {buffer.GetDesc().size / stride, stride};
            _state.instanceBuffer = IntrusivePtr<IGpuBuffer>(&buffer);
            _state.firstInstance = firstInstance;
            GpuCommand command;
            command.kind = GpuCommandKind::SetInstanceBuffer;
            command.buffer = &buffer;
            command.instances = _state.instances;
            command.firstInstance = firstInstance;
            commands.push_back(std::move(command));
        }

        void SetFrameStorage(const GpuFrameStorage& storage) override {
            if (!RequirePass("SetFrameStorage")) {
                return;
            }
            if (!storage.Empty() && (storage.index >= _storageBlocks.size() || _storageBlocks[storage.index].handle != storage)) {
                Fail("SetFrameStorage got a block this frame did not add");
                return;
            }
            _state.storage = storage;
            GpuCommand command;
            command.kind = GpuCommandKind::SetFrameStorage;
            command.storage = storage;
            commands.push_back(std::move(command));
        }

        using IGpuDevice::SetTexture;
        void SetTexture(uint32_t slot, ITexture& texture, const TextureSampling& sampling) override {
            if (!RequirePass("SetTexture")) {
                return;
            }
            if (slot >= kMaxTextureSlots) {
                Fail(Format("texture slot {} is past the {} slots", slot, kMaxTextureSlots));
                return;
            }
            _state.textures[slot] = &texture;
            _state.samplings[slot] = sampling;
            _state.depthTextures[slot] = nullptr;
            _state.targetTextures[slot] = nullptr;
            GpuCommand command;
            command.kind = GpuCommandKind::SetTexture;
            command.textureSlot = slot;
            command.texture = &texture;
            command.sampling = sampling;
            commands.push_back(std::move(command));
        }

        void SetDepthTexture(uint32_t slot, IGpuDepthTexture& texture) override {
            if (!RequirePass("SetDepthTexture")) {
                return;
            }
            if (slot >= kMaxTextureSlots) {
                Fail(Format("texture slot {} is past the {} slots", slot, kMaxTextureSlots));
                return;
            }
            if (_passDesc.depth && _passDesc.depth->texture == &texture) {
                Fail("SetDepthTexture got the depth attachment of the open pass");
                return;
            }
            const auto* recorded = dynamic_cast<const RecordedGpuDepthTexture*>(&texture);
            if (recorded == nullptr || !recorded->IsWritten()) {
                Fail("SetDepthTexture got a depth texture no earlier pass has written");
                return;
            }
            _state.depthTextures[slot] = &texture;
            _state.samplings[slot] = {};
            _state.textures[slot] = nullptr;
            _state.targetTextures[slot] = nullptr;
            GpuCommand command;
            command.kind = GpuCommandKind::SetDepthTexture;
            command.textureSlot = slot;
            command.depthTexture = &texture;
            commands.push_back(std::move(command));
        }

        void SetTargetTexture(uint32_t slot, IRenderTarget& target) override {
            if (!RequirePass("SetTargetTexture")) {
                return;
            }
            const bool written = std::find(_writtenTargets.begin(), _writtenTargets.end(), &target) != _writtenTargets.end();
            if (GpuValidation valid = ValidateTargetTexture(slot, _passDesc.target == &target, written); !valid) {
                Fail(valid.error());
                return;
            }
            _state.targetTextures[slot] = &target;
            _state.samplings[slot] = {};
            _state.textures[slot] = nullptr;
            _state.depthTextures[slot] = nullptr;
            GpuCommand command;
            command.kind = GpuCommandKind::SetTargetTexture;
            command.textureSlot = slot;
            command.targetTexture = &target;
            commands.push_back(std::move(command));
        }

        void SetConstants(ConstantsSlot slot, Span<const std::byte> bytes) override {
            if (!RequirePass("SetConstants")) {
                return;
            }
            if (_state.pipeline == nullptr) {
                Fail("SetConstants without a pipeline");
                return;
            }
            if (GpuValidation valid = ValidateConstants(_state.pipeline->GetDesc(), slot, bytes.size()); !valid) {
                Fail(valid.error());
                return;
            }
            _state.constants[static_cast<size_t>(slot)].assign(bytes.begin(), bytes.end());
            _state.constantsSet[static_cast<size_t>(slot)] = true;
            GpuCommand command;
            command.kind = GpuCommandKind::SetConstants;
            command.constantsSlot = slot;
            command.constants.assign(bytes.begin(), bytes.end());
            commands.push_back(std::move(command));
        }

        void SetViewport(const Rect& rect) override {
            if (!RequirePass("SetViewport")) {
                return;
            }
            _state.viewport = rect;
            GpuCommand command;
            command.kind = GpuCommandKind::SetViewport;
            command.rect = rect;
            commands.push_back(std::move(command));
        }

        void SetScissor(const Rect& rect) override {
            if (!RequirePass("SetScissor")) {
                return;
            }
            _state.scissor = rect;
            GpuCommand command;
            command.kind = GpuCommandKind::SetScissor;
            command.rect = rect;
            commands.push_back(std::move(command));
        }

        void DrawIndexedInstanced(uint32_t indexCount, uint32_t firstIndex, int32_t vertexOffset, uint32_t instanceCount) override {
            if (!RequirePass("DrawIndexed")) {
                return;
            }
            if (_state.pipeline == nullptr) {
                Fail("DrawIndexed without a pipeline");
                return;
            }
            if ((_state.vertexBuffer == nullptr && _state.frameVertices.empty()) || (_state.indexBuffer == nullptr && _state.frameIndices.empty())) {
                Fail("DrawIndexed without a vertex buffer and an index buffer");
                return;
            }
            const PipelineDesc& desc = _state.pipeline->GetDesc();
            for (size_t slot = 0; slot < kConstantsSlotCount; ++slot) {
                if (desc.ConstantsSize(static_cast<ConstantsSlot>(slot)) != 0 && !_state.constantsSet[slot]) {
                    Fail(Format("DrawIndexed before the constants of slot {} were set", slot));
                    return;
                }
            }
            const auto indexCapacity = static_cast<uint32_t>(_state.indexBuffer != nullptr ? _state.indexBuffer->GetDesc().size / IndexTypeSize(_state.indexType) : _state.frameIndices.size());
            if (GpuValidation inside = ValidateIndexRange(indexCount, firstIndex, indexCapacity); !inside) {
                Fail(inside.error());
                return;
            }
            if (GpuValidation fits = ValidateInstancedDraw(desc, _state.instances, _state.firstInstance, instanceCount); !fits) {
                Fail(fits.error());
                return;
            }
            if (GpuValidation fits = ValidateStorageDraw(desc, _state.storage); !fits) {
                Fail(fits.error());
                return;
            }
            if (instanceCount == 0) {
                return;
            }
            RecordedDraw draw;
            draw.instanceCount = instanceCount;
            draw.instances = _state.instances;
            draw.instanceBuffer = _state.instanceBuffer.Get();
            draw.firstInstance = _state.firstInstance;
            if (desc.IsInstanced()) {
                const Vector<std::byte>& block = _state.instanceBuffer ? static_cast<const RecordedGpuBuffer*>(_state.instanceBuffer.Get())->GetBytes() : _instanceBlocks[_state.instances.index].bytes;
                const auto first = block.begin() + size_t{_state.firstInstance} * _state.instances.stride;
                draw.instanceBytes.assign(first, first + size_t{instanceCount} * _state.instances.stride);
            }
            draw.storage = _state.storage;
            if (desc.storageStride != 0) {
                draw.storageBytes = _storageBlocks[_state.storage.index].bytes;
            }
            draw.pipeline = _state.pipeline;
            draw.vertexBuffer = _state.vertexBuffer;
            draw.indexBuffer = _state.indexBuffer;
            draw.indexType = _state.indexType;
            draw.frameVertices = _state.frameVertices;
            draw.frameIndices = _state.frameIndices;
            draw.constants = _state.constants;
            draw.textures = _state.textures;
            draw.depthTextures = _state.depthTextures;
            draw.targetTextures = _state.targetTextures;
            draw.samplings = _state.samplings;
            draw.viewport = _state.viewport;
            draw.scissor = _state.scissor;
            draw.indexCount = indexCount;
            draw.firstIndex = firstIndex;
            draw.vertexOffset = vertexOffset;
            draws.push_back(std::move(draw));
            GpuCommand command;
            command.kind = GpuCommandKind::DrawIndexed;
            command.indexCount = indexCount;
            command.firstIndex = firstIndex;
            command.vertexOffset = vertexOffset;
            command.instanceCount = instanceCount;
            commands.push_back(std::move(command));
        }

        /// How many recorded commands are of @p kind
        [[nodiscard]] size_t CountCommands(GpuCommandKind kind) const {
            return static_cast<size_t>(std::count_if(commands.begin(), commands.end(), [kind](const GpuCommand& command) { return command.kind == kind; }));
        }

        /// The recorded commands of @p kind, in order
        [[nodiscard]] Vector<const GpuCommand*> CommandsOf(GpuCommandKind kind) const {
            Vector<const GpuCommand*> result;
            for (const GpuCommand& command : commands) {
                if (command.kind == kind) {
                    result.push_back(&command);
                }
            }
            return result;
        }

        [[nodiscard]] bool IsPassOpen() const {
            return _passOpen;
        }

        Vector<GpuCommand> commands;
        Vector<RecordedDraw> draws;
        Vector<String> errors;  ///< one reason per call that broke a rule
        uint32_t buffersCreated = 0;
        uint32_t pipelinesCreated = 0;
        uint32_t pipelinesRefused = 0;
        /// A description this answers true for is refused, as a driver may
        MoveOnlyFunction<bool(const PipelineDesc&)> refusePipeline;
        uint32_t depthTexturesCreated = 0;
        /// What SupportsColorFormat(Rgba16Float) answers: a test of the fallback of a device without float targets sets it false
        bool supportsRgba16Float = true;
        /// What GetMaxAnisotropy() answers
        uint32_t maxAnisotropy = kMaxTextureAnisotropy;

    private:
        IntrusivePtr<LiveCounts> _live = New<LiveCounts>();

        /// What is bound in the open pass
        struct BoundState {
            const IGpuPipeline* pipeline = nullptr;
            const IGpuBuffer* vertexBuffer = nullptr;
            const IGpuBuffer* indexBuffer = nullptr;
            IndexType indexType = IndexType::Uint32;
            Vector<std::byte> frameVertices;  // empty unless SetFrameGeometry() bound them
            Vector<uint32_t> frameIndices;    // the same
            Array<Vector<std::byte>, kConstantsSlotCount> constants;
            Array<bool, kConstantsSlotCount> constantsSet{};
            Array<const ITexture*, kMaxTextureSlots> textures{};
            Array<const IGpuDepthTexture*, kMaxTextureSlots> depthTextures{};
            Array<const IRenderTarget*, kMaxTextureSlots> targetTextures{};
            Array<TextureSampling, kMaxTextureSlots> samplings{};
            Rect viewport;
            Rect scissor;
            GpuFrameInstances instances;
            IntrusivePtr<IGpuBuffer> instanceBuffer;  // held: a caller may release it before the draw
            uint32_t firstInstance = 0;
            GpuFrameStorage storage;
        };

        struct StorageBlock {
            GpuFrameStorage handle;
            Vector<std::byte> bytes;
        };

        struct InstanceBlock {
            GpuFrameInstances handle;
            Vector<std::byte> bytes;
        };

        void Fail(String reason) {
            errors.push_back(std::move(reason));
        }

        bool RequirePass(const char* call) {
            if (!_passOpen) {
                Fail(Format("{} outside a pass", call));
            }
            return _passOpen;
        }

        bool _passOpen = false;
        PassDesc _passDesc;
        Vector<const IRenderTarget*> _writtenTargets;  ///< the targets of the passes opened so far, as a backend marks a target written
        BoundState _state;
        Vector<InstanceBlock> _instanceBlocks;
        Vector<StorageBlock> _storageBlocks;
        uint64_t _frame = 0;
    };

    /// Takes the calls of a frame and records none, so that what the renderer above allocates is all there is to count
    class QuietFrameDevice : public RecordingGpuDevice {
    public:
        void BeginPass(const PassDesc&) override {}
        void EndPass() override {}
        void SetPipeline(IGpuPipeline&) override {}
        void SetVertexBuffer(IGpuBuffer&) override {}
        void SetIndexBuffer(IGpuBuffer&, IndexType) override {}
        void SetFrameGeometry(Span<const std::byte>, Span<const uint32_t>) override {}
        void SetViewport(const Rect&) override {}
        void SetScissor(const Rect&) override {}
        using IGpuDevice::SetTexture;
        void SetTexture(uint32_t, ITexture&, const TextureSampling&) override {}
        void SetDepthTexture(uint32_t, IGpuDepthTexture&) override {}
        void SetTargetTexture(uint32_t, IRenderTarget&) override {}
        void SetConstants(ConstantsSlot, Span<const std::byte>) override {}
        void SetFrameInstances(const GpuFrameInstances&, uint32_t) override {}
        void SetFrameStorage(const GpuFrameStorage&) override {}
        void SetInstanceBuffer(IGpuBuffer&, uint32_t, uint32_t) override {}
        void DrawIndexedInstanced(uint32_t, uint32_t, int32_t, uint32_t) override {}
        GpuFrameInstances AddFrameInstances(Span<const std::byte> bytes, uint32_t stride) override {
            return {static_cast<uint32_t>(bytes.size() / stride), stride};
        }
        GpuFrameStorage AddFrameStorage(Span<const std::byte> bytes, uint32_t stride) override {
            return {static_cast<uint32_t>(bytes.size() / stride), stride};
        }
    };

}  // namespace BECore::Tests
