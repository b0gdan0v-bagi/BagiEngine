#pragma once

#include <BECore/Math/Vec3.h>
#include <BECore/Math/Vec4.h>
#include <BECore/Renderer/Render3D/MeshData.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <cstdint>

namespace BECore {

    /// How many joints move one vertex
    inline constexpr size_t kInfluencesPerVertex = 4;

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
    struct ModelBounds {
        Vec3 min;
        Vec3 max;
    };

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
    };

    CORE_ENUM(ModelImageFormat, uint8_t, Png, Jpeg)

    /// An image as the file holds it: not decoded
    struct ModelImage {
        ModelImageFormat format = ModelImageFormat::Png;
        Vector<uint8_t> bytes;
    };

    /// The content of a model file on the CPU. Every index in it is in range.
    struct ModelData {
        Vector<ModelMesh> meshes;  ///< the meshes of the file, in its order
        Vector<ModelMaterial> materials;
        Vector<ModelImage> images;  ///< only the images a material uses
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
