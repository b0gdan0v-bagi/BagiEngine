#pragma once

#include <Events/EventBase.h>
#include <cstdint>

namespace BECore {

    class Scene;

    /**
     * @brief SceneEditHistory undid or redid steps in `scene`, which holds the result
     *
     * Once per call of `Undo`, `Redo` or `JumpTo` that had something to do, after the last step. The edits the history makes when they are first done send
     * nothing: their caller knows.
     */
    struct SceneEditAppliedEvent : public EventBase<SceneEditAppliedEvent> {
        Scene* scene = nullptr;
        uint64_t node = 0;         ///< the runtime id of the node to select: the one the last change was on; 0 when that change took it out
        bool treeChanged = false;  ///< nodes or components were added, removed or moved, so what a handler kept of the scene may be gone

        SceneEditAppliedEvent() = default;
        SceneEditAppliedEvent(Scene* s, uint64_t n, bool tree) : scene(s), node(n), treeChanged(tree) {}
    };

}  // namespace BECore
