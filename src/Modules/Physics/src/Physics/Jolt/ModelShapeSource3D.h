#pragma once

// Jolt.h comes first: every other Jolt header relies on what it defines
// clang-format off
#include <Jolt/Jolt.h>
#include <Jolt/Math/Float3.h>
// clang-format on
#include <BECore/Model/ModelData.h>
#include <BECore/Types/Types.h>
#include <cstdint>

/**
 * @file ModelShapeSource3D.h
 * @brief The geometry of a model at rest, as the points and triangles a collider is cooked from
 *
 * Every number that reaches Jolt is composed here with Jolt's math, never with `Mat4`, `ModelTransform::ToMat4()` or `ComputeWorldMatrices()` of
 * BECore (they compile with floating-point contraction), so the bits are those of every platform (`Physics/CLAUDE.md`, "Determinism").
 *
 * The geometry is what the nodes of the file carry: each node with a mesh adds the vertices of every primitive of that mesh, placed by the node's
 * rest transform composed with those of its parents. A node with a skin adds them as stored: glTF ignores the transform of a skinned node, and a
 * file's rest pose is its bind pose. A mesh that no node carries adds nothing, as it is not drawn. Normals, texture coordinates, materials and
 * skin influences are not read. The unit is the model's.
 *
 * A collision part (ModelNode::collision) is no part of that geometry: CollectModelParts3D() gives each of them by itself.
 */

namespace BECore {

    /// An indexed triangle list, counter-clockwise as the model's, three indices per triangle
    struct ModelTriangles3D {
        Vector<JPH::Float3> vertices;
        Vector<uint32_t> indices;
    };

    /// The points of one collision part, placed as the drawn meshes are
    struct ModelPart3D {
        PoolString node;  ///< the name of the part's node, for a message
        Vector<JPH::Float3> points;
    };

    /// The collision parts of the model in the order of its nodes; none for a model without them
    [[nodiscard]] Vector<ModelPart3D> CollectModelParts3D(const ModelData& model);

    /// Appends the vertices of the model to @p points, in the order of its nodes and primitives; nothing for a model with none
    void AppendModelPoints3D(const ModelData& model, Vector<JPH::Float3>& points);

    /**
     * @brief Appends the triangles of the model to @p triangles: the vertices as AppendModelPoints3D() gives them and the indices of each primitive
     * moved by the vertices before it
     *
     * A node whose matrix mirrors (a negative determinant) gets its triangles turned round, so they face the way they are drawn.
     */
    void AppendModelTriangles3D(const ModelData& model, ModelTriangles3D& triangles);

}  // namespace BECore
