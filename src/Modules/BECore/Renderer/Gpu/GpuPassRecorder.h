#pragma once

#include <BECore/Math/Rect.h>
#include <BECore/Renderer/Gpu/GpuTypes.h>
#include <BECore/Renderer/Gpu/GpuValidation.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <cstddef>
#include <cstdint>

namespace BECore {

    class IGpuDepthTexture;
    class IRenderTarget;

    /// The kinds of calls a GPU device drops
    CORE_ENUM(GpuFault, uint8_t, PassOrder, Pass, Pipeline, Buffer, Texture, Constants, Draw)

    /// Closed: no pass. Skipped: a pass of a frame that records nothing. In2DPass: between Enter2DPass() and Leave2DPass()
    CORE_ENUM(GpuPassState, uint8_t, Closed, Recording, Skipped, In2DPass)

    /// What GpuPassRecorder::CheckDraw() says of a draw: it breaks a rule, it would show nothing (so it is neither recorded nor counted), or it
    /// is to be recorded
    CORE_ENUM(GpuDrawAnswer, uint8_t, Dropped, Nothing, Draw)

    /// Where a GpuPassRecorder says what it refused: every time, so what is said once is the sink's business
    class IGpuFaultSink {
    public:
        virtual ~IGpuFaultSink() = default;
        virtual void Report(GpuFault fault, StringView reason) = 0;
    };

    /// The sink of a backend's device: one line in the log per kind of fault, so that a frame loop with a bug does not flood it
    class GpuFaultLog final : public IGpuFaultSink {
    public:
        /// @p device starts the line, a literal
        explicit GpuFaultLog(StringView device) : _device(device) {}

        void Report(GpuFault fault, StringView reason) override;

    private:
        StringView _device;
        uint32_t _reported = 0;  // a bit per GpuFault
    };

    /// What an open pass draws into
    struct GpuPassAttachments {
        uint32_t width = 0;
        uint32_t height = 0;
        bool hasColor = true;
        ColorFormat colorFormat = ColorFormat::Output;
        const IRenderTarget* target = nullptr;    ///< null for the back buffer; compared, never read
        const IGpuDepthTexture* depth = nullptr;  ///< null without a depth attachment; compared, never read
    };

    /**
     * @brief The rules of the recording calls of IGpuDevice, for whoever implements it: the pass, what is bound in it, the blocks of the frame
     * and whether a call may go on.
     *
     * A device keeps the native objects and records; it asks here before it does, and a call that is answered false (reported to the sink
     * where it broke a rule, silent in a skipped frame) records nothing. The methods that bind or check a binding are for a call that
     * RequirePass() let through. What only the device can know stays with it: whether a resource is its own, whether it got the memory.
     * A good draw allocates nothing. Main thread only.
     */
    class GpuPassRecorder {
    public:
        /// @p faults outlives the recorder
        explicit GpuPassRecorder(IGpuFaultSink& faults) : _faults(faults) {}

        /// For a fault the device finds itself
        void Report(GpuFault fault, StringView reason) {
            _faults.Report(fault, reason);
        }

        /// The device records nothing any more: no pass is open, and no call is reported for that from now on
        void Stop();
        /// No pass is open, nothing is bound, and the blocks of the frame before name nothing
        void BeginFrame();
        /// The frame is closed without a submit: no pass is open and nothing is bound
        void Abandon();

        [[nodiscard]] GpuPassState GetState() const {
            return _state;
        }
        /// A pass of the device is recording; the 2D pass is none
        [[nodiscard]] bool IsRecording() const {
            return _state == GpuPassState::Recording;
        }
        /// False for a call that may record nothing: in a skipped frame, and (reported) outside a pass
        [[nodiscard]] bool RequirePass(StringView call);

        /// First of BeginPass(): false while a pass is open, and after Stop()
        [[nodiscard]] bool MayBeginPass();
        /// The frame records nothing: the calls up to EndPass() are dropped without a word
        void SkipPass() {
            _state = GpuPassState::Skipped;
        }
        /// ValidatePassDesc()
        [[nodiscard]] bool AcceptsPass(const PassDesc& desc);
        /// ValidateDepthSize() for the depth attachment of a pass that has a color one of @p width x @p height pixels
        [[nodiscard]] bool AcceptsDepthSize(const IGpuDepthTexture& depth, uint32_t width, uint32_t height);
        /// The pass of the device is open: nothing is bound, the viewport and the scissor are the whole target
        void OpenPass(const GpuPassAttachments& attachments);
        /// EndPass(): true when the device has a pass to end
        [[nodiscard]] bool EndPass();
        /// For the present: true (reported) when a pass is still recording, which the device then ends; a skipped one is closed here
        [[nodiscard]] bool IsPassLeftOpen();
        /// The calls that follow go into a 2D pass of a backend over a target of @p width x @p height pixels, which is no pass of the device.
        /// @p newPass: nothing counts as bound, and the viewport and the scissor are the whole target; else what the last one left stays
        void Enter2DPass(uint32_t width, uint32_t height, bool newPass);
        void Leave2DPass() {
            _state = GpuPassState::Closed;
        }

        /// ValidateFrameInstances()
        [[nodiscard]] bool AcceptsInstanceData(size_t byteCount, uint32_t stride);
        /// The handle of a block the device has placed. Its index counts the blocks of this kind since BeginFrame(), so the device finds what it
        /// appends to a list of its own there
        [[nodiscard]] GpuFrameInstances AddInstanceBlock(uint32_t count, uint32_t stride);
        /// ValidateFrameStorage()
        [[nodiscard]] bool AcceptsStorageData(size_t byteCount, uint32_t stride);
        /// AddInstanceBlock() for a storage block
        [[nodiscard]] GpuFrameStorage AddStorageBlock(uint32_t count, uint32_t stride);

        /// @p desc stays alive while it is bound: until the pass ends or the next BindPipeline(). @p textureSlots: how many slots, from 0, the
        /// shader reads. The constants have to be set again
        [[nodiscard]] bool BindPipeline(const PipelineDesc& desc, uint32_t textureSlots);
        [[nodiscard]] bool BindVertexBuffer(const BufferDesc& desc);
        [[nodiscard]] bool BindIndexBuffer(const BufferDesc& desc, IndexType type);
        /// ValidateFrameGeometry(); BindFrameGeometry() or GiveUpFrameGeometry() follows
        [[nodiscard]] bool AcceptsFrameGeometry(size_t vertexBytes, size_t indexCount);
        void BindFrameGeometry(uint32_t indexCount);
        /// The device got no memory for the geometry: what was bound is given up, so no draw is made of it
        void GiveUpFrameGeometry();
        /// An empty block gives up what was bound
        [[nodiscard]] bool BindFrameInstances(const GpuFrameInstances& instances, uint32_t firstInstance);
        [[nodiscard]] bool BindInstanceBuffer(const BufferDesc& desc, uint32_t stride, uint32_t firstInstance);
        /// An empty block gives up what was bound
        [[nodiscard]] bool BindFrameStorage(const GpuFrameStorage& storage);
        /// A slot below kMaxTextureSlots
        [[nodiscard]] bool AcceptsSlot(uint32_t slot);
        /// @p slot, which AcceptsSlot() took, holds a texture
        void BindTexture(uint32_t slot) {
            _bound.filledSlots |= 1u << slot;
        }
        /// @p written: an earlier pass has written the texture
        [[nodiscard]] bool BindDepthTexture(uint32_t slot, const IGpuDepthTexture& texture, bool written);
        /// ValidateTargetTexture()
        [[nodiscard]] bool BindTargetTexture(uint32_t slot, const IRenderTarget& target, bool written);
        /// True when the device is to take the block: false (reported) without a pipeline or for another size than it declares, and without
        /// a word for the empty block of a slot it does not read. SetConstantsBound() follows
        [[nodiscard]] bool AcceptsConstants(ConstantsSlot slot, size_t byteCount);
        /// @p bound false: the device could not take the block, so the slot has none, and not the one before
        void SetConstantsBound(ConstantsSlot slot, bool bound) {
            _bound.constantsSet[+slot] = bound;
        }
        /// The viewport to give the API (ViewportInTarget()); nothing for one without a pixel, under which no draw is recorded
        [[nodiscard]] Optional<Rect> SetViewport(const Rect& rect);
        /// The same for the scissor (ScissorInTarget())
        [[nodiscard]] Optional<GpuPixelRect> SetScissor(const Rect& rect);

        /// The draw checks of IGpuDevice::DrawIndexedInstanced(), RequirePass() among them
        [[nodiscard]] GpuDrawAnswer CheckDraw(uint32_t indexCount, uint32_t firstIndex, uint32_t instanceCount);

        [[nodiscard]] const GpuFrameInstances& GetInstances() const {
            return _bound.instances;
        }
        [[nodiscard]] uint32_t GetFirstInstance() const {
            return _bound.firstInstance;
        }
        [[nodiscard]] const GpuFrameStorage& GetStorage() const {
            return _bound.storage;
        }

    private:
        /// What is bound, as far as the rules ask
        struct Bound {
            const PipelineDesc* pipeline = nullptr;
            uint32_t textureSlots = 0;
            uint32_t filledSlots = 0;  // a bit per slot that holds a texture of any kind
            uint32_t indexCapacity = 0;
            bool hasVertexBuffer = false;
            Array<bool, kConstantsSlotCount> constantsSet{};
            GpuFrameInstances instances;
            uint32_t firstInstance = 0;
            GpuFrameStorage storage;
        };

        /// False, reported as @p fault, when @p result is an error
        [[nodiscard]] bool Passes(const GpuValidation& result, GpuFault fault);
        [[nodiscard]] bool HasAllInputs();
        void StartTarget(uint32_t width, uint32_t height);

        IGpuFaultSink& _faults;
        GpuPassState _state = GpuPassState::Closed;
        bool _stopped = false;
        GpuPassAttachments _attachments;
        bool _viewportEmpty = false;
        bool _scissorEmpty = false;
        Bound _bound;
        Vector<GpuFrameInstances> _instanceBlocks;  // as they were handed out since BeginFrame()
        Vector<GpuFrameStorage> _storageBlocks;     // the same
        uint64_t _frame = 0;                        // counts BeginFrame(), which dates a block
    };

}  // namespace BECore
