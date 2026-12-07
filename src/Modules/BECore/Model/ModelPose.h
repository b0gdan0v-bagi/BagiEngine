#pragma once

#include <BECore/Math/Mat4.h>
#include <BECore/Model/ModelData.h>
#include <BECore/Types/Types.h>

/**
 * A clip into the matrices that draw a model: ResetToRest(), SampleClip(), ComputeWorldMatrices(), ComputeSkinPalette(). Pure functions over a
 * ModelData: any thread, one pose each. The outputs are the caller's, so a pose and its matrices that are kept allocate nothing after the first
 * time.
 */
namespace BECore {

    /// Where the nodes of one model are at a moment
    struct ModelPose {
        Vector<ModelTransform> locals;  ///< one per node of the model; a node with a `matrix` keeps that and ignores its own here
    };

    void ResetToRest(const ModelData& model, ModelPose& pose);

    /**
     * @brief Writes the transforms that @p clip animates at @p time (seconds) and leaves the rest of @p pose as it was, so clips stack.
     *
     * Before the first key of a channel its first value holds, after the last key its last one: looping is the caller's.
     * @param pose of the model of the clip (ResetToRest() sizes it)
     */
    void SampleClip(const ModelClip& clip, float time, ModelPose& pose);

    /// The matrix of every node from its space to the space of the model; @p pose is of this model
    void ComputeWorldMatrices(const ModelData& model, const ModelPose& pose, Vector<Mat4>& world);

    /**
     * @brief One matrix per joint of @p skin, from the space of the mesh at rest to the space of the model in the pose: what the influences of a
     * vertex blend.
     *
     * As glTF says, the transform of the node that holds the skinned mesh is not part of it: only the joints (and their ancestors) move the mesh.
     * @param world the matrices ComputeWorldMatrices() gave for the model of the skin
     */
    void ComputeSkinPalette(const ModelSkin& skin, Span<const Mat4> world, Vector<Mat4>& palette);

}  // namespace BECore
