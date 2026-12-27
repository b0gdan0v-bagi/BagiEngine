#pragma once

#include <BECore/Types/Types.h>
#include <CoreSdlGpu/SdlGpuFailureStreak.h>
#include <cstddef>
#include <cstdint>

struct SDL_GPUBuffer;
struct SDL_GPUCommandBuffer;
struct SDL_GPUCopyPass;
struct SDL_GPUDevice;
struct SDL_GPUTransferBuffer;

namespace BECore {

    /**
     * The geometry of one frame of SdlGpuDevice: a vertex, an index and an instance buffer, each behind a transfer buffer, which the sets and the
     * blocks of instances of a frame are appended to, and a buffer of its own for each storage block of a frame, since SDL binds a storage buffer
     * from its start. The buffer of a block is cycled, so a frame in flight keeps what it reads.
     *
     * SDL records no copy inside a render pass, so the copies of a frame go into a command buffer of their own, which Submit() hands to the GPU
     * before the frame's one. They share one copy pass, open until then: a pass per set is an encoder of the driver per 2D batch.
     *
     * The first set of a frame cycles the buffers, away from what earlier frames still read; the sets after it go beside it, never over it. A
     * buffer that is full is followed by a bigger one that holds the whole frame, so a steady frame makes none. A set is bound as soon as it is
     * added, a block of instances at any later time of its frame, so an outgrown instance buffer is released only by the next BeginFrame().
     *
     * The copy of the first set of a buffer is recorded at once: the buffer is cycled by it, and a draw binds the buffer as it is after that.
     * The later sets wait in the transfer buffer and are recorded together, by Submit() or before their buffer is outgrown: a copy per set costs
     * much of the submission of a 2D batch.
     */
    class SdlGpuFrameGeometry {
    public:
        /// Where one set was put, as byte offsets
        struct Range {
            SDL_GPUBuffer* vertices = nullptr;
            uint32_t vertexOffset = 0;
            SDL_GPUBuffer* indices = nullptr;
            uint32_t indexOffset = 0;
        };

        /// Where one block of instances was put
        struct InstanceRange {
            SDL_GPUBuffer* buffer = nullptr;
            uint32_t offset = 0;  ///< bytes
        };

        /// @p device and @p failures, the frame's streak, are alive until Destroy()
        void Initialize(SDL_GPUDevice& device, SdlGpuFailureStreak& failures) {
            _device = &device;
            _failures = &failures;
        }

        /// Drops the copies not yet submitted and releases the buffers. Safe to repeat
        void Destroy();

        /// A new frame: the buffers are filled from the start again, and the ranges of the frame before name nothing
        void BeginFrame();

        /// Copies both; nothing (logged) when SDL fails
        [[nodiscard]] Optional<Range> Add(Span<const std::byte> vertices, Span<const std::byte> indices);

        /// Copies a block of instances; nothing (logged) when SDL fails. The range holds until the next BeginFrame()
        [[nodiscard]] Optional<InstanceRange> AddInstances(Span<const std::byte> bytes);

        /// Copies a storage block into a buffer it has to itself until the next BeginFrame(), from its first byte on; null (logged) when SDL
        /// fails
        [[nodiscard]] SDL_GPUBuffer* AddStorage(Span<const std::byte> bytes);

        /// Hands the copies of the frame to the GPU; called before the command buffer whose draws read them is submitted
        void Submit();

        /// The bytes of the vertex, the index, the instance and the storage buffers
        [[nodiscard]] uint64_t GetCapacity() const;

    private:
        /// One buffer and the transfer buffer of the same size that fills it
        struct Stream {
            SDL_GPUBuffer* buffer = nullptr;
            SDL_GPUTransferBuffer* source = nullptr;
            uint32_t capacity = 0;
            uint32_t used = 0;      ///< bytes this frame has taken
            uint32_t recorded = 0;  ///< of `used`, the bytes whose copy is in the copy pass; those behind wait in `source`
        };

        /// The open copy pass of the command buffer of the copies, begun when there is none; null (logged) when SDL fails
        [[nodiscard]] SDL_GPUCopyPass* EnsureCopyPass();
        void EndCopyPass();
        /// The offset @p bytes were put at; @p usage is the SDL usage of the buffer
        [[nodiscard]] Optional<uint32_t> Append(SDL_GPUCopyPass& pass, Stream& stream, uint32_t usage, Span<const std::byte> bytes);
        [[nodiscard]] bool Grow(SDL_GPUCopyPass& pass, Stream& stream, uint32_t usage, uint64_t needed);
        /// Records the copy of what waits in @p stream, if anything does
        void RecordCopy(SDL_GPUCopyPass& pass, Stream& stream, bool cycle);
        void Release(Stream& stream);
        void ReleaseOutgrown();

        SDL_GPUDevice* _device = nullptr;
        SdlGpuFailureStreak* _failures = nullptr;
        // The command buffer of the copies, null while the frame has none to submit
        SDL_GPUCommandBuffer* _copies = nullptr;
        // Open in _copies from the first copy until Submit() or Destroy()
        SDL_GPUCopyPass* _pass = nullptr;
        Stream _vertices;
        Stream _indices;
        Stream _instances;
        Vector<Stream> _outgrown;  // instance buffers a block of this frame may still be bound from
        Vector<Stream> _storage;   // one per storage block of a frame, as many as the frame with the most had
        size_t _storageUsed = 0;   // the ones this frame has taken
    };

}  // namespace BECore
