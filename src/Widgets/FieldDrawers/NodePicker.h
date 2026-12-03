#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/Types/Types.h>

namespace BECore {

    class SceneNode;

    /**
     * @brief The picker of a node by its name: the tree of the nodes below @p root, with a search box and "(none)" first
     *
     * The call, its answer and @p id are those of the pickers of AssetPicker.h. A value is a name alone, so it stands for the first node of that name,
     * depth first: the list and the button's tooltip say when @p current names no node or several. An unnamed node is not offered, its children are.
     * The tree is read at every call that needs it and no node is kept.
     */
    [[nodiscard]] Optional<PoolString> DrawNodePicker(const char* id, const SceneNode& root, StringView current);

}  // namespace BECore
