#pragma once

#include <BECore/Renderer/Gpu/GpuTypes.h>
#include <BECore/Types/Types.h>
#include <cstddef>
#include <cstdint>

namespace BECore {

    /**
     * The geometry of one frame of WebGlDevice: a vertex and an index buffer, which the sets of a frame are appended to. There are two pairs,
     * taken in turn, so a frame never writes what the one before it may still be drawn from, and a set never goes over one of its own frame.
     * A buffer that is full is followed by a bigger one that holds the whole frame, so a steady frame makes none. Main thread only.
     */
    class WebGlFrameGeometry {
    public:
        /// Where one set was put: the GL buffers and the byte offsets in them
        struct Range {
            uint32_t vertices = 0;
            uint32_t vertexOffset = 0;
            uint32_t indices = 0;
            uint32_t indexOffset = 0;
        };

        /// The pairs of buffers: how many frames a set stays unwritten
        static constexpr size_t kFrameCount = 2;

        /// Deletes the buffers, while the context is current. Safe to repeat
        void Destroy();

        /// A new frame: the other pair of buffers, filled from the start
        void BeginFrame();

        /// Copies both; nothing (logged) when a buffer cannot be made. It leaves no vertex array bound
        [[nodiscard]] Optional<Range> Add(Span<const std::byte> vertices, Span<const std::byte> indices);

        /// The bytes of all the buffers
        [[nodiscard]] uint64_t GetCapacity() const;

    private:
        struct Stream {
            uint32_t buffer = 0;
            uint32_t capacity = 0;
            uint32_t used = 0;  ///< bytes this frame has taken
        };

        /// The offset @p bytes were put at, in the buffer of @p stream
        [[nodiscard]] static Optional<uint32_t> Append(Stream& stream, BufferUsage usage, Span<const std::byte> bytes);
        static void Release(Stream& stream);

        Array<Stream, kFrameCount> _vertices{};
        Array<Stream, kFrameCount> _indices{};
        size_t _current = 0;
    };

}  // namespace BECore
