#pragma once

#include <BECore/Renderer/Gpu/GpuTypes.h>
#include <BECore/Types/Types.h>
#include <cstddef>
#include <cstdint>

namespace BECore {

    /**
     * The geometry and the instance data of one frame of WebGlDevice: a vertex, an index and an instance buffer, which the sets of a frame are
     * appended to. There are two sets of buffers, taken in turn, so a frame never writes what the one before it may still be drawn from, and a
     * set never goes over one of its own frame. A buffer that is full is followed by a bigger one that holds the whole frame, so a steady
     * frame makes none. Main thread only.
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

        /// Where a block of instances was put
        struct InstanceRange {
            uint32_t buffer = 0;
            uint32_t offset = 0;
        };

        /// The sets of buffers: how many frames a set stays unwritten
        static constexpr size_t kFrameCount = 2;

        /// Deletes the buffers, while the context is current. Safe to repeat
        void Destroy();

        /// A new frame: the other set of buffers, filled from the start
        void BeginFrame();

        /// Copies both; nothing (logged) when a buffer cannot be made. It leaves no vertex array bound
        [[nodiscard]] Optional<Range> Add(Span<const std::byte> vertices, Span<const std::byte> indices);

        /// Copies a block of instances; nothing (logged) when a buffer cannot be made. The range stays as it is until the next BeginFrame(),
        /// whatever is added behind it
        [[nodiscard]] Optional<InstanceRange> AddInstances(Span<const std::byte> bytes);

        /// The bytes of all the buffers
        [[nodiscard]] uint64_t GetCapacity() const;

    private:
        struct Stream {
            uint32_t buffer = 0;
            uint32_t capacity = 0;
            uint32_t used = 0;  ///< bytes this frame has taken
        };

        /// The offset @p bytes were put at, in the buffer of @p stream. A buffer left behind for a bigger one is put into @p outgrown, or deleted
        /// without one
        [[nodiscard]] static Optional<uint32_t> Append(Stream& stream, BufferUsage usage, Span<const std::byte> bytes, Vector<uint32_t>* outgrown = nullptr);
        static void Release(Stream& stream);
        void ReleaseOutgrown();

        Array<Stream, kFrameCount> _vertices{};
        Array<Stream, kFrameCount> _indices{};
        Array<Stream, kFrameCount> _instances{};
        // Instance buffers of this frame that a block handed out may still name
        Vector<uint32_t> _outgrown;
        size_t _current = 0;
    };

}  // namespace BECore
