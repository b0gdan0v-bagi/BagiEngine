#pragma once

#include <BECore/Model/ModelData.h>
#include <BECore/Renderer/IRenderer.h>
#include <BECore/Renderer/Render3D/MeshData.h>
#include <BECore/Types/Types.h>
#include <cstdint>
#include <expected>

namespace BECore {

    /// The most texels of a side of one view of a flat picture
    inline constexpr uint32_t kImpostorViewSide = 256;
    /// The most sample tests of one bake, a vertex and a triangle counting as one at least: what bounds its time whatever the model holds
    inline constexpr uint64_t kMaxImpostorSampleTests = uint64_t{1} << 26;

    /// The Material::alphaCutoff a card is drawn with: low, so that a far crown does not thin out where the mips average its alpha
    inline constexpr float kImpostorCutoff = 0.35f;

    /// A flat picture of a model and the card that shows it
    struct ModelImpostor {
        PixelBuffer picture;  ///< straight alpha, the colour sRGB: the view along -Z in the left part, the one along -X in the right one
        /// Two crossed upright planes through the middle of the model's box, in the space of the model, each seen from both its sides
        MeshData card;
    };

    /**
     * @brief Draws @p model at rest, at level 0, from two sides on the CPU: the colour of its materials with no light on it
     *
     * Skinned primitives, lower levels and collision parts are left out. The same input gives the same bytes. Pure: any thread.
     *
     * @param images the base colour images of the model, decoded, at their indices of ModelData::images; a missing or empty one is white
     * @return why there is no picture: nothing of the model shows, its box has no height or no width, a value of it is not a number, or it
     * asks for more than kMaxImpostorSampleTests
     */
    [[nodiscard]] std::expected<ModelImpostor, String> BakeModelImpostor(const ModelData& model, Span<const PixelBuffer> images);

}  // namespace BECore
