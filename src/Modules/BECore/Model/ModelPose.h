#pragma once

#include <BECore/Math/Mat4.h>
#include <BECore/Model/ModelData.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/Types/Types.h>

/**
 * A clip into the matrices that draw a model: ResetToRest(), SampleClip(), ComputeWorldMatrices(), ComputeSkinPalette(); two poses into one
 * with BlendPose(). Pure functions over a
 * ModelData: any thread, one pose each. The outputs are the caller's, so a pose and its matrices that are kept allocate nothing after the first
 * time.
 */
namespace BECore {

    /// Where the nodes of one model are at a moment
    struct ModelPose {
        Vector<ModelTransform> locals;  ///< one per node of the model; a node with a `matrix` keeps that and ignores its own here
    };

    void ResetToRest(const ModelData& model, ModelPose& pose);

    /// How far each part of a node moves toward another transform, 0 to 1
    struct ModelBlendWeights {
        float translation = 0.0f;
        float rotation = 0.0f;
        float scale = 0.0f;
    };

    /// Moves @p transform toward @p target: translation and scale linearly, rotation by Slerp. A weight of 0 or less (or not a number) leaves the
    /// part, 1 or more takes the target's
    void BlendTransform(ModelTransform& transform, const ModelTransform& target, const ModelBlendWeights& weights);

    /**
     * @brief BlendTransform() of every node of @p pose toward the same node of @p target, all parts by @p weight; both are of one model.
     * @param mask one entry per node (MakeNodeMask()), a node with false is left; empty takes every node
     */
    void BlendPose(ModelPose& pose, const ModelPose& target, float weight, Span<const bool> mask = {});

    /// The first node of @p model named @p name; none of an empty name
    [[nodiscard]] Optional<uint32_t> FindNode(const ModelData& model, PoolString name);

    /// One entry per node: true for every node named one of @p roots and for everything below it. A name that no node has adds nothing
    void MakeNodeMask(const ModelData& model, Span<const PoolString> roots, Vector<bool>& mask);

    /**
     * @brief Writes the transforms that @p clip animates at @p time (seconds) and leaves the rest of @p pose as it was, so clips stack.
     *
     * Before the first key of a channel its first value holds, after the last key its last one: looping is the caller's.
     * @param pose of the model of the clip (ResetToRest() sizes it)
     */
    void SampleClip(const ModelClip& clip, float time, ModelPose& pose);

    /// The local transform of node @p node as @p clip has it at @p time: what the clip does not animate is at rest
    [[nodiscard]] ModelTransform SampleNode(const ModelData& model, const ModelClip& clip, uint32_t node, float time);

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
