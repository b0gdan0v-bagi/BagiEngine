#pragma once

#include <BECore/Types/Types.h>

namespace BECore {

    /**
     * @brief The entry of a new object of the component, UI element or UI component class @p typeName, as `scene_snapshot` writes one, in the form
     * `scene_put` and `scene_add_node` take
     *
     * Nothing for another type, for an unknown one and for one whose new object is not taken back as data. It allocates and loads the entry, so it is
     * never a per-frame path. Interns nothing.
     */
    [[nodiscard]] Optional<String> MakeSceneEntryExample(StringView typeName);

}  // namespace BECore
