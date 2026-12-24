#pragma once

#include <BECore/Types/Types.h>
#include <cstdint>

namespace BECore {

    /**
     * @brief A SceneNode::GetRuntimeId() as a reflected value, 0 for no node: what an event names a node by
     *
     * Written and read as the number (the node id of `scene_tree`); TypeDesc::nodeId tells it from a number, and a script gets a node value for it.
     */
    struct NodeId {
        uint64_t value = 0;

        bool operator==(const NodeId&) const = default;
    };

}  // namespace BECore
