#pragma once

#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Reflection/TextView.h>
#include <cstdint>

namespace BECore {

    /// The answer of `undo` and `redo` (`SceneControlUndo.cpp`). `scene` looks at the name of the active scene, which outlives the answer
    struct SceneUndoAnswer {
        BE_CLASS(SceneUndoAnswer)

        /// The steps the history moved over, those it had to drop included
        BE_REFLECT_FIELD uint64_t applied = 0;
        BE_REFLECT_FIELD bool canRedo = false;
        BE_REFLECT_FIELD bool canUndo = false;
        /// The steps the history holds after the call
        BE_REFLECT_FIELD uint64_t count = 0;
        BE_REFLECT_FIELD bool dirty = false;
        /// A step no longer fitted the scene and was dropped
        BE_REFLECT_FIELD bool dropped = false;
        /// The number of steps that are applied
        BE_REFLECT_FIELD uint64_t position = 0;
        BE_REFLECT_FIELD TextView scene;
    };

    /// A step of `history`. `author` and `label` look at the step, which lives until the history changes: the answer is written before that
    struct SceneHistoryStepAnswer {
        BE_CLASS(SceneHistoryStepAnswer)

        BE_REFLECT_FIELD bool applied = false;
        BE_REFLECT_FIELD TextView author;
        /// From the oldest step the history holds, which is 0
        BE_REFLECT_FIELD uint64_t index = 0;
        BE_REFLECT_FIELD TextView label;
    };

}  // namespace BECore
