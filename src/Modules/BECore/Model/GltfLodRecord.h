#pragma once

#include <BECore/Control/JsonView.h>
#include <BECore/Control/JsonWriter.h>
#include <BECore/Types/Types.h>
#include <cstddef>
#include <cstdint>
#include <expected>

namespace BECore {

    /// The member of `asset.extras` by which the levels this engine made are told from any other
    inline constexpr StringView kGltfLodRecordKey = "bagiLods";

    /// What a file held before its levels were appended: each list of the document and the buffer only grew at its end
    struct GltfLodRecord {
        size_t nodes = 0;
        size_t meshes = 0;
        size_t accessors = 0;
        size_t bufferViews = 0;
        size_t binaryLength = 0;
    };

    /// The `asset` member of a document, as @p asset has it and with @p record; @p asset is absent or an object with `extras` absent or one
    void WriteGltfLodAsset(JsonWriter& writer, Optional<JsonView> asset, const GltfLodRecord& record);

    /**
     * @brief The `.glb` of @p bytes, which ImportGlb reads, without the levels its record names; none when it has no record.
     *
     * The record is a claim of an untrusted file, so it is held against the whole document: refused unless everything past its numbers is a
     * level listed by `MSFT_lod` or data of one, and nothing else refers to any of it.
     */
    [[nodiscard]] std::expected<Optional<Vector<uint8_t>>, String> CutGltfLods(Span<const uint8_t> bytes);

}  // namespace BECore
