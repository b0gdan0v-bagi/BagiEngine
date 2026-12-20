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

    /**
     * @brief The picker of the node a reference names: the tree of the nodes below @p root, with a search box and "(none)" first
     *
     * With @p componentType only a node that has a component of that class is offered. A generated node and what is below it are not, since a file holds no
     * such node, and a locked node's row is disabled. @p current is the node named now, null for none.
     *
     * @return The node clicked, null for "(none)"; empty while nothing was clicked
     */
    [[nodiscard]] Optional<SceneNode*> DrawNodeReferencePicker(const char* id, const SceneNode& root, const SceneNode* current, StringView componentType);

}  // namespace BECore
