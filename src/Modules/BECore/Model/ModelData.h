#pragma once

#include <BECore/Math/Aabb.h>
#include <BECore/Math/Mat4.h>
#include <BECore/Math/Quat.h>
#include <BECore/Math/Vec3.h>
#include <BECore/Math/Vec4.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/Renderer/Render3D/MeshData.h>
#include <BECore/Renderer/TextureSampling.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <cmath>
#include <cstdint>

namespace BECore {

    /// How many joints move one vertex
    inline constexpr size_t kInfluencesPerVertex = 4;

    /// The most joints of a skin. The matrices of a skin go to the vertex shader in one block, which phones and WebGL2 keep small
    inline constexpr uint32_t kMaxSkinJoints = 128;

    /// What moves one vertex of a skinned primitive. The weights sum to 1; a slot of weight 0 names joint 0, except the first one of a vertex
    /// the file gave no weight at all, which keeps its joint and takes the whole weight.
    struct ModelSkinInfluence {
        Array<uint8_t, kInfluencesPerVertex> joints{};  ///< into the joints of the skin
        Array<float, kInfluencesPerVertex> weights{};
    };

    /// Triangles of one material
    struct ModelPrimitive {
        MeshData mesh;
        Vector<ModelSkinInfluence> influences;  ///< one per vertex of `mesh`; empty when the primitive is not skinned
        Optional<uint32_t> material;            ///< into ModelData::materials; none is the default material of glTF
    };

    /// An axis-aligned box in the space of the mesh
    using ModelBounds = Aabb;

    struct ModelMesh {
        Vector<ModelPrimitive> primitives;  ///< empty when the file's primitives are all of a kind that is not read
        ModelBounds bounds;                 ///< of the vertices at rest, not of any pose
    };

    CORE_ENUM(ModelAlphaMode, uint8_t, Opaque, Mask, Blend)

    struct ModelMaterial {
        Vec4 baseColorFactor{1.0f, 1.0f, 1.0f, 1.0f};  ///< linear, not sRGB
        Optional<uint32_t> baseColorImage;             ///< into ModelData::images; the image is sRGB
        Optional<uint32_t> normalImage;                ///< into ModelData::images; a tangent space normal map
        float normalScale = 1.0f;
        ModelAlphaMode alphaMode = ModelAlphaMode::Opaque;
        float alphaCutoff = 0.5f;  ///< of ModelAlphaMode::Mask
        bool doubleSided = false;
        // Of glTF's metallic-roughness model, with its defaults
        float metallicFactor = 1.0f;                ///< 0 to 1
        float roughnessFactor = 1.0f;               ///< 0 to 1
        Optional<uint32_t> metallicRoughnessImage;  ///< into ModelData::images; a data image: roughness in green, metallic in blue
        Optional<uint32_t> occlusionImage;          ///< into ModelData::images; a data image: occlusion in red
        float occlusionStrength = 1.0f;             ///< 0 to 1
        Vec3 emissiveFactor;                        ///< linear, from 0; the file's 0 to 1 times KHR_materials_emissive_strength, so it may pass 1
        Optional<uint32_t> emissiveImage;           ///< into ModelData::images; the image is sRGB
        SurfaceWraps wraps;                         ///< how the sampler of each map's texture reads it past UV 0 to 1
    };

    /// The most KHR_materials_emissive_strength the import takes: the strength is a plain number of the file, and a hostile one must not make an unbounded light
    inline constexpr float kMaxEmissiveStrength = 1000.0f;

    CORE_ENUM(ModelImageFormat, uint8_t, Png, Jpeg)

    /// An image as the file holds it: not decoded
    struct ModelImage {
        ModelImageFormat format = ModelImageFormat::Png;
        Vector<uint8_t> bytes;
    };

    /// The unit quaternion along @p value (x, y, z, w) of any length; the identity when it gives no direction (zero, not finite)
    [[nodiscard]] inline Quat UnitRotation(const Vec4& value) {
        // In doubles: the square of a large float is infinite
        const double x = value.x;
        const double y = value.y;
        const double z = value.z;
        const double w = value.w;
        const double length = std::sqrt(x * x + y * y + z * z + w * w);
        if (!(length > 0.0) || !std::isfinite(length)) {
            return {};
        }
        return {static_cast<float>(x / length), static_cast<float>(y / length), static_cast<float>(z / length), static_cast<float>(w / length)};
    }

    /// The local transform of a node: scale first, then rotation, then translation
    struct ModelTransform {
        Vec3 translation;
        Quat rotation;
        Vec3 scale{1.0f, 1.0f, 1.0f};

        [[nodiscard]] constexpr Mat4 ToMat4() const {
            Mat4 result = rotation.ToMat4();
            for (size_t row = 0; row < 3; ++row) {
                result(row, 0) *= scale.x;
                result(row, 1) *= scale.y;
                result(row, 2) *= scale.z;
            }
            result(0, 3) = translation.x;
            result(1, 3) = translation.y;
            result(2, 3) = translation.z;
            return result;
        }
    };

    struct ModelNode {
        PoolString name;            ///< empty when the file gives none
        Optional<uint32_t> parent;  ///< into ModelData::nodes, always before this node
        ModelTransform rest;        ///< not used when `matrix` is set
        Optional<Mat4> matrix;      ///< the file gave the local transform as a matrix; no clip animates such a node
        Optional<uint32_t> mesh;    ///< into ModelData::meshes
        Optional<uint32_t> skin;    ///< into ModelData::skins; moves the skinned primitives of `mesh`
        Optional<uint32_t> lod;     ///< into ModelData::lods: this node is level 0 of them
        /// Into ModelData::meshes: the node is a collision part (GltfCollision.h), whose points are one convex shape. Never set together with
        /// `mesh`, `skin` or `lod`, so whatever draws or picks the model does not see it
        Optional<uint32_t> collision;
        /// A level of another node, or below one: it is not drawn, picked or collided with on its own
        bool isLowerLevel = false;
    };

    /// The levels of detail of one node (`MSFT_lod`)
    struct ModelLod {
        /// Level 1 and lower, into ModelData::nodes: of each only `mesh` and `skin` are used, at the place of the node with the levels
        Vector<uint32_t> levels;
        /// One per level with level 0 first, so `levels.size() + 1`, none above the one before it. A value is the size on screen at the middle
        /// of the fade from its level to the next, or for the last one to nothing (`Model/CLAUDE.md`, "On the GPU"). A scattered field with a
        /// flat picture does not read the last value
        Vector<float> screenSizes;
    };

    struct ModelSkin {
        Vector<uint32_t> joints;           ///< into ModelData::nodes, in the file's order: what ModelSkinInfluence::joints index
        Vector<Mat4> inverseBindMatrices;  ///< one per joint: from the space of the mesh to the space of the joint
    };

    CORE_ENUM(ModelChannelPath, uint8_t, Translation, Rotation, Scale)
    CORE_ENUM(ModelInterpolation, uint8_t, Linear, Step, CubicSpline)

    /// The values of one key of a CubicSpline channel: in-tangent, value, out-tangent
    inline constexpr uint32_t kValuesPerCubicKey = 3;

    /// The keys of one part of the transform of one node
    struct ModelChannel {
        uint32_t node = 0;  ///< into ModelData::nodes
        ModelChannelPath path = ModelChannelPath::Translation;
        ModelInterpolation interpolation = ModelInterpolation::Linear;
        Vector<float> times;  ///< seconds from 0, strictly increasing, at least one
        /// One per time; of CubicSpline kValuesPerCubicKey per time. A rotation is a unit quaternion (x, y, z, w), its tangents are not; a
        /// translation and a scale leave w at 0
        Vector<Vec4> values;
    };

    struct ModelClip {
        PoolString name;        ///< the file's, `clip<n>` of the n-th animation without one; two clips may share a name
        float duration = 0.0f;  ///< seconds: the last key of any channel
        Vector<ModelChannel> channels;
    };

    /// The content of a model file on the CPU. Every index in it is in range.
    struct ModelData {
        Vector<ModelMesh> meshes;  ///< the meshes of the file, in its order
        Vector<ModelMaterial> materials;
        Vector<ModelImage> images;  ///< only the images a material uses
        Vector<ModelNode> nodes;    ///< the whole hierarchy of the file, every parent before its children; not in the file's order
        Vector<ModelSkin> skins;    ///< the skins of the file, in its order
        Vector<ModelClip> clips;    ///< the animations of the file, in its order
        Vector<ModelLod> lods;      ///< of the nodes that have a mesh and levels
        Vector<String> warnings;    ///< what the file holds and the engine does not show, each said once

        void AddWarning(StringView warning) {
            for (const String& known : warnings) {
                if (StringView(known) == warning) {
                    return;
                }
            }
            warnings.emplace_back(warning);
        }
    };

}  // namespace BECore
