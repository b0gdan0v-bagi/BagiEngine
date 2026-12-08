#pragma once

#include <BECore/Types/Types.h>
#include <CoreWebGl/WebGlFrameGeometry.h>
#include <cstddef>
#include <cstdint>

namespace BECore {

    /**
     * The storage blocks of one frame of WebGlDevice, which GL ES 3.0 has no buffer for: each is an RGBA32F texture of its own, a texel per
     * 16 bytes from texel 0, row after row of kWebGlStorageRowTexels. There are two sets of textures, taken in turn like the buffers of
     * WebGlFrameGeometry. A texture is kept for the later frames and replaced by a taller one when a block does not fit it, so a steady frame
     * makes none. Main thread only.
     */
    class WebGlFrameStorage {
    public:
        /// Deletes the textures, while the context is current. Safe to repeat
        void Destroy();

        /// A new frame: the other set of textures, from the first block on
        void BeginFrame();

        /// The texture that holds @p bytes (at least one), until the next BeginFrame(); 0 (logged) when none can be made, which includes more
        /// rows than the longest side @p maxSide of a texture
        [[nodiscard]] uint32_t Add(Span<const std::byte> bytes, uint32_t maxSide);

        /// The bytes of all the textures
        [[nodiscard]] uint64_t GetCapacity() const;

    private:
        struct Block {
            uint32_t texture = 0;
            uint32_t rows = 0;
        };

        Array<Vector<Block>, WebGlFrameGeometry::kFrameCount> _blocks;
        // What is uploaded: aligned for floats and of whole texels, which the bytes of a caller need not be
        Vector<float> _upload;
        size_t _current = 0;
        size_t _used = 0;  // blocks of this frame
    };

}  // namespace BECore
