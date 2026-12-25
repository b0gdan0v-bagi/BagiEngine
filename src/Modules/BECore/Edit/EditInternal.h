#pragma once

#include <BECore/Edit/ComponentEdit.h>
#include <BECore/Types/Types.h>

namespace BECore {

    class UICanvasComponent;
    class UIElement;

    // What the files of this folder share and nothing outside it uses

    /// The saved name of a node and of a canvas element
    inline constexpr StringView kNameField = "name";

    /// Why a change of node files is refused outside the edited state
    inline constexpr const char* kNotWhilePlaying = "the app runs: a node file is changed while the scenes are edited";

    /// The element at @p indices below `elements` of @p canvas; null for the canvas itself and where there is none
    [[nodiscard]] UIElement* FindAuthoredElement(const UICanvasComponent& canvas, const UIElementPath& indices);

}  // namespace BECore
