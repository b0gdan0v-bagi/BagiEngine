#pragma once

#include <BECore/Types/Types.h>
#include <cstdint>

namespace BECore {

    class Scene;

    /**
     * @brief Selects and reveals the node of @p scene with @p runtimeId, turning a paged layout to the Scene page: what a row of a list that names a node does.
     *
     * A list outlives its nodes: for a node that is gone, or no scene, a warning toast that names it by @p name (when there is one) and false.
     */
    bool JumpToSceneNode(Scene* scene, uint64_t runtimeId, StringView name);

}  // namespace BECore
