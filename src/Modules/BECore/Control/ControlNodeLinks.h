#pragma once

#include <cstdint>

namespace BECore {

    class SceneNode;

    /// The node of a link argument (`JsonDeserializer::SetNodeResolver`), by the runtime id `scene_tree` lists: a node of any loaded scene that
    /// is not on its way out, else nullptr
    [[nodiscard]] SceneNode* FindLiveNode(uint64_t id);

}  // namespace BECore
