#pragma once

#include <BECore/Math/Vec3.h>
#include <BECore/Model/ModelData.h>
#include <BECore/Model/ModelSimplify.h>
#include <BECore/Types/Types.h>
#include <cstdint>

namespace BECore {

    /// A connected piece of at most this many triangles is a card, a leaf or a tuft, which is kept or dropped whole
    inline constexpr uint32_t kMaxCardTriangles = 64;
    /// The most a kept card grows, so that a far crown does not turn into a few huge leaves
    inline constexpr float kMaxCardScale = 3.0f;

    /// Whether the primitives of @p material are foliage to thin and not only surfaces to simplify: cut out, see-through or two-sided
    [[nodiscard]] bool IsCardMaterial(const ModelMaterial& material);

    /// A primitive at one level of detail: the vertices of the source it keeps and the triangles over them
    struct ModelReducedMesh {
        Vector<uint32_t> vertices;  ///< into the vertices of the source, ascending; every other attribute is taken from these
        Vector<Vec3> positions;     ///< one per entry of `vertices`: where it stands at this level
        Vector<uint32_t> indices;   ///< three per triangle, into `vertices`
    };

    /// The triangles @p indices, over the vertices of @p mesh, as a level of their own: only the used vertices, where they stood
    [[nodiscard]] ModelReducedMesh CompactModelMesh(const ModelMeshView& mesh, Span<const uint32_t> indices);

    /**
     * @brief The level of a card material with about @p ratio of the triangles of @p mesh.
     *
     * Whole cards are dropped, spread evenly through space, and each kept one grows about its own middle so that the cards keep their total
     * area, up to kMaxCardScale. At least one card stays. Pieces larger than a card are simplified to the same ratio. The same input gives
     * the same answer.
     */
    [[nodiscard]] ModelReducedMesh ThinModelCards(const ModelMeshView& mesh, float ratio);

}  // namespace BECore
