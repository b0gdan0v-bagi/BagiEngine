#pragma once

#include <Events/EventBase.h>
#include <cstdint>

namespace BECore {

    class Scene;

    /**
     * @brief SceneEditHistory is about to undo, redo or roll back steps in `scene`: whoever holds an edit open on it takes its writes back, so the steps meet what they
     * were recorded over (`SceneEditHistory::SuspendEdit`). SceneEditAppliedEvent follows
     */
    struct SceneEditApplyingEvent : public EventBase<SceneEditApplyingEvent> {
        Scene* scene = nullptr;

        SceneEditApplyingEvent() = default;
        explicit SceneEditApplyingEvent(Scene* s) : scene(s) {}
    };

    /**
     * @brief SceneEditHistory undid, redid or rolled back steps in `scene`, which holds the result
     *
     * Once per call of `Undo`, `Redo`, `JumpTo` or `RollbackGroup` that had something to do, after the last step. The edits the history makes when they are
     * first done send nothing: their caller knows.
     */
    struct SceneEditAppliedEvent : public EventBase<SceneEditAppliedEvent> {
        Scene* scene = nullptr;
        uint64_t node = 0;         ///< the runtime id of the node to select: the one the last change was on; 0 when that change took it out
        bool treeChanged = false;  ///< nodes or components were added, removed or moved, so what a handler kept of the scene may be gone

        SceneEditAppliedEvent() = default;
        SceneEditAppliedEvent(Scene* s, uint64_t n, bool tree) : scene(s), node(n), treeChanged(tree) {}
    };

}  // namespace BECore
