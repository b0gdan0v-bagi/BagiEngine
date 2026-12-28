#pragma once

#include <BECore/Model/ModelData.h>
#include <BECore/Types/Types.h>
#include <cstdint>
#include <expected>

namespace BECore {

    /// The most vertices and indices one file may decode into, over all its primitives, and the most keys over all channels of its animations:
    /// primitives and channels can share their accessors, so the size of a file does not bound what it stands for
    inline constexpr uint32_t kMaxModelVertices = 1u << 21;
    inline constexpr uint32_t kMaxModelIndices = 1u << 23;
    inline constexpr uint32_t kMaxModelKeys = 1u << 22;
    /// The most vertices and indices the nodes of a model may place where their geometry is copied out node by node, as for a collider: any
    /// number of nodes may name one mesh, so the limits above do not bound that
    inline constexpr uint32_t kMaxPlacedVertices = 1u << 22;
    inline constexpr uint32_t kMaxPlacedIndices = 1u << 24;

    /**
     * @brief Reads a binary glTF 2.0 file, or says why it cannot: the sentence names what is wrong, not the file.
     *
     * Safe on any bytes (`Model/CLAUDE.md`). Pure: no file, no service, so any thread may call it. What is skipped or shown differently than the
     * file asks is in ModelData::warnings.
     */
    [[nodiscard]] std::expected<ModelData, String> ImportGlb(Span<const uint8_t> bytes);

}  // namespace BECore
