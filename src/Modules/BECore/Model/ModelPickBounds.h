#pragma once

#include <BECore/Math/Mat4.h>
#include <BECore/Model/ModelData.h>
#include <BECore/Renderer/Render3D/JointBounds.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/FunctionRef.h>
#include <cstdint>

/**
 * Boxes that stand for the triangles of a model where those would cost too much, as in picking: one per primitive that its node moves as a
 * whole, one per joint of a skinned one. Pure functions over a ModelData: any thread.
 */
namespace BECore {

    struct ModelPrimitiveBounds {
        ModelBounds rest;  ///< of every vertex
        /// Of a skinned primitive: only the joints that move a vertex with a weight above 0, each an index into the joints of the skin, so into
        /// its palette
        Vector<JointBounds> joints;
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

    /// The axis-aligned box around every box VisitPosedBounds() gives, in the space of the model; none when it gives none. Allocates nothing
    [[nodiscard]] Optional<ModelBounds> ComputePosedBounds(const ModelData& model, const ModelMeshBounds& bounds, Span<const Mat4> world, Span<const Vector<Mat4>> palettes);

    /// What ComputeAnimatedSkinBounds() grows its box by on every side, as a share of the box's longest side
    inline constexpr float kAnimatedSkinBoundsMargin = 0.1f;

    /**
     * @brief A box in the space of the model around its skinned primitives in the poses its clips give, so that culling needs no pose.
     *
     * The rest pose, and each clip alone over it at each of its keys and halfway between two, every level of detail included; then grown by
     * kAnimatedSkinBoundsMargin. The samples do not prove every pose: a turn between two keys, a fade between clips and layers that mix them
     * can reach past what they saw, which the margin is for. A clip that walks the root without root motion widens the box by the walk.
     * None when the model has no skinned primitive. Allocates; costs a pose per sample, so it is made once per model.
     *
     * @param bounds ComputeMeshBounds() of this model
     */
    [[nodiscard]] Optional<ModelBounds> ComputeAnimatedSkinBounds(const ModelData& model, const ModelMeshBounds& bounds);

}  // namespace BECore
