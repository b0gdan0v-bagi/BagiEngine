#pragma once

#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Reflection/TextView.h>
#include <BECore/Types/Types.h>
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

    /// One field a step of `history` changed. `before` and `after` look at the command and are cut at a limit of bytes
    struct SceneHistoryEditAnswer {
        BE_CLASS(SceneHistoryEditAnswer)

        BE_REFLECT_FIELD TextView after;
        BE_REFLECT_FIELD TextView before;
        BE_REFLECT_FIELD String path;
        /// Only when `before` or `after` was cut
        BE_REFLECT_FIELD Optional<bool> truncated;
    };

    /// A step of `history`. `author` and `label` look at the step, which lives until the history changes: the answer is written before that
    struct SceneHistoryStepAnswer {
        BE_CLASS(SceneHistoryStepAnswer)

        BE_REFLECT_FIELD bool applied = false;
        BE_REFLECT_FIELD TextView author;
        /// The class of the component a step edited; only for a step of `ComponentEditCommand`s
        BE_REFLECT_FIELD Optional<TextView> component;
        /// The fields the step changed, the first ones only; absent for a step that is no component edit
        BE_REFLECT_FIELD Optional<Vector<SceneHistoryEditAnswer>> edits;
        /// How many of the changed fields `edits` leaves out; only when it does
        BE_REFLECT_FIELD Optional<uint64_t> editsOmitted;
        /// From the oldest step the history holds, which is 0
        BE_REFLECT_FIELD uint64_t index = 0;
        BE_REFLECT_FIELD TextView label;
        /// The path of the node of the first component edit, as the other methods read it; absent when no node of the active scene has it any more
        BE_REFLECT_FIELD Optional<String> node;
    };

}  // namespace BECore
