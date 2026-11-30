#pragma once

#include <BECore/Types/Types.h>
#include <BECore/UI/UIAnchorPresets.h>
#include <BECore/UI/UIRectSpec.h>
#include <BECore/Utils/EnumUtils.h>
#include <cstdint>

namespace BECore {

    /// Which cells of the anchor grid there are: all of them, or those a `UIAnchor` shorthand names (the nine points and the stretch of both axes)
    CORE_ENUM(AnchorGridCells, uint8_t, All, Shorthands)

    /// The shorthand that names the anchors and the pivot of @p preset; empty for an edge anchor, which only the explicit fields of a rect write
    [[nodiscard]] Optional<UIAnchor> AnchorOfPreset(const UIAnchorPreset& preset);

    /**
     * @brief The grid of `UIAnchorPresets`, a button per cell with the preset's name as its tooltip; a cell left out keeps its place empty
     *
     * ImGui only: the caller has a window or a popup open. @p current is the cell drawn as the chosen one, null for none.
     * @return the preset clicked in this frame, or null
     */
    const UIAnchorPreset* DrawAnchorGrid(const UIAnchorPreset* current, AnchorGridCells cells = AnchorGridCells::All);

}  // namespace BECore
