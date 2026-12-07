#pragma once

#include <BECore/Types/Types.h>
#include <cstddef>
#include <cstdint>

struct SDL_GPUBuffer;
struct SDL_GPUCommandBuffer;
struct SDL_GPUCopyPass;
struct SDL_GPUDevice;
struct SDL_GPUTransferBuffer;

namespace BECore {

    /**
     * The geometry of one frame of SdlGpuDevice: a vertex and an index buffer, each behind a transfer buffer, which the sets of a frame are
     * appended to.
     *
     * SDL records no copy inside a render pass, so the copies of a frame go into a command buffer of their own, which Submit() hands to the GPU
     * before the frame's one. The first set of a frame cycles the buffers, away from what earlier frames still read; the sets after it go beside
     * it, never over it. A buffer that is full is followed by a bigger one that holds the whole frame, so a steady frame makes none.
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

        /// @p device is alive until Destroy()
        void Initialize(SDL_GPUDevice& device) {
            _device = &device;
        }

        /// Drops the copies not yet submitted and releases the buffers. Safe to repeat
        void Destroy();

        /// A new frame: the buffers are filled from the start again
        void BeginFrame() {
            _vertices.used = 0;
            _indices.used = 0;
        }

        /// Copies both; nothing (logged) when SDL fails
        [[nodiscard]] Optional<Range> Add(Span<const std::byte> vertices, Span<const std::byte> indices);

        /// Hands the copies of the frame to the GPU; called before the command buffer whose draws read them is submitted
        void Submit();

        /// The bytes of the vertex and the index buffer
        [[nodiscard]] uint64_t GetCapacity() const {
            return uint64_t{_vertices.capacity} + _indices.capacity;
        }

    private:
        /// One buffer and the transfer buffer of the same size that fills it
        struct Stream {
            SDL_GPUBuffer* buffer = nullptr;
            SDL_GPUTransferBuffer* source = nullptr;
            uint32_t capacity = 0;
            uint32_t used = 0;  ///< bytes this frame has taken
        };

        /// The offset @p bytes were put at; @p usage is the SDL usage of the buffer
        [[nodiscard]] Optional<uint32_t> Append(SDL_GPUCopyPass& pass, Stream& stream, uint32_t usage, Span<const std::byte> bytes);
        [[nodiscard]] bool Grow(Stream& stream, uint32_t usage, uint64_t needed);
        void Release(Stream& stream);

        SDL_GPUDevice* _device = nullptr;
        // The command buffer of the copies, null while the frame has none to submit
        SDL_GPUCommandBuffer* _copies = nullptr;
        Stream _vertices;
        Stream _indices;
    };

}  // namespace BECore
