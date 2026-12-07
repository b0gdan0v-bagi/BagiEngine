#pragma once

#include <BECore/Math/Mat4.h>
#include <BECore/Model/ModelData.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/FunctionRef.h>
#include <cstdint>

/**
 * Boxes that stand for the triangles of a model where those would cost too much, as in picking: one per primitive that its node moves as a
 * whole, one per joint of a skinned one. Pure functions over a ModelData: any thread.
 */
namespace BECore {

    /// The vertices of a primitive that one joint moves, at rest
    struct ModelJointBounds {
        uint32_t joint = 0;  ///< into the joints of the skin, so into its palette
        ModelBounds bounds;
    };

    struct ModelPrimitiveBounds {
        ModelBounds rest;                 ///< of every vertex
        Vector<ModelJointBounds> joints;  ///< of a skinned primitive: only the joints that move a vertex with a weight above 0
    };

    /// Parallel to ModelData::meshes, and each to the primitives of its mesh
    using ModelMeshBounds = Vector<Vector<ModelPrimitiveBounds>>;

    [[nodiscard]] ModelMeshBounds ComputeMeshBounds(const ModelData& model);

    /**
     * @brief Calls @p visit with each box of @p model in a pose; what @p matrix does to @p bounds is a box in the space of the model.
     *
     * What places a primitive is what places it in the picture (ModelRenderData::AppendInstances()). Allocates nothing.
     *
     * @param bounds ComputeMeshBounds() of this model
     * @param world ComputeWorldMatrices() of the pose
     * @param palettes ComputeSkinPalette() of the pose: one per skin
     */
    void VisitPosedBounds(const ModelData& model, const ModelMeshBounds& bounds, Span<const Mat4> world, Span<const Vector<Mat4>> palettes,
                          FunctionRef<void(const Mat4& matrix, const ModelBounds& bounds)> visit);

    /// The axis-aligned box around @p bounds moved by the affine @p matrix
    [[nodiscard]] ModelBounds TransformBounds(const Mat4& matrix, const ModelBounds& bounds);

    /// The axis-aligned box around every box VisitPosedBounds() gives, in the space of the model; none when it gives none. Allocates nothing
    [[nodiscard]] Optional<ModelBounds> ComputePosedBounds(const ModelData& model, const ModelMeshBounds& bounds, Span<const Mat4> world, Span<const Vector<Mat4>> palettes);

}  // namespace BECore
