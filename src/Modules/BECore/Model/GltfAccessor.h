#pragma once

#include <BECore/Control/JsonView.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <cstdint>
#include <expected>

namespace BECore {

    CORE_ENUM(GltfComponentType, uint8_t, Int8, Uint8, Int16, Uint16, Uint32, Float32)
    CORE_ENUM(GltfElementType, uint8_t, Scalar, Vec2, Vec3, Vec4, Mat4)

    /**
     * @brief A typed view of the binary chunk. GltfBuffers::Open() makes one only when every element lies inside the chunk, so the reads check no
     * bounds; it borrows the chunk.
     */
    struct GltfAccessor {
        const uint8_t* data = nullptr;  ///< the first element
        uint32_t count = 0;             ///< elements, at least one
        uint32_t stride = 0;            ///< bytes from an element to the next
        GltfComponentType componentType = GltfComponentType::Float32;
        GltfElementType elementType = GltfElementType::Scalar;
        bool normalized = false;  ///< an integer stands for a number in -1..1 or 0..1

        [[nodiscard]] uint32_t ComponentCount() const;

        /// The bytes of one element, without what the stride adds
        [[nodiscard]] uint32_t ElementSize() const;

        /// Every component of every element into @p out (resized), element after element, a matrix column by column; refused when a float is
        /// not finite
        [[nodiscard]] std::expected<void, String> ReadFloats(Vector<float>& out) const;

        /// ReadFloats() for indices: refused unless the components are unsigned integers that are not normalized
        [[nodiscard]] std::expected<void, String> ReadUints(Vector<uint32_t>& out) const;
    };

    /// The bufferViews and accessors of one document over its binary chunk. Borrows the tape of the document and the chunk.
    class GltfBuffers {
    public:
        /// Refused: a buffer that is not the binary chunk (a `uri`, a second buffer) or that is longer than the chunk
        [[nodiscard]] static std::expected<GltfBuffers, String> Create(JsonView document, Span<const uint8_t> binary);

        /// The bytes of bufferView @p index
        [[nodiscard]] std::expected<Span<const uint8_t>, String> View(uint32_t index) const;

        /// Accessor @p index. Refused: sparse, no bufferView, an unknown type, a range outside its view
        [[nodiscard]] std::expected<GltfAccessor, String> Open(uint32_t index) const;

    private:
        Span<const uint8_t> _buffer;
        bool _hasBuffer = false;
        Vector<JsonView> _views;
        Vector<JsonView> _accessors;
    };

}  // namespace BECore
