#pragma once

#include <BECore/Control/JsonView.h>
#include <BECore/Model/ModelData.h>
#include <BECore/Types/Types.h>
#include <cstdint>
#include <expected>

namespace BECore {

    inline constexpr StringView kGltfLodExtension = "MSFT_lod";
    /// The member of a node's `extras` that gives the screen sizes of its levels
    inline constexpr StringView kGltfCoverageKey = "MSFT_screencoverage";

    /// The screen size level 0 is drawn down to when the file names none
    inline constexpr float kDefaultLodScreenSize = 0.25f;
    /// Of each further level's default screen size to the one before it
    inline constexpr float kDefaultLodScreenSizeRatio = 0.5f;

    /**
     * @brief Reads `MSFT_lod` of the nodes of @p document, and their `MSFT_screencoverage`, into @p model, whose nodes are read already.
     *
     * A node that is a level has no levels of its own, so no level leads back to where it came from. Without a coverage list the values are the
     * defaults above and the last is 0: the model is never dropped.
     *
     * @param nodeOfFile what ImportGltfSkeleton() returned
     */
    [[nodiscard]] std::expected<void, String> ImportGltfLods(JsonView document, Span<const uint32_t> nodeOfFile, ModelData& model);

}  // namespace BECore
