#pragma once

#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Reflection/TextView.h>
#include <cstdint>

namespace BECore {

    /// The answers of `edit_begin`, `edit_commit` and `edit_rollback` (`SceneControlGroup.cpp`). `author`, `label` and `scene` look at texts that outlive the answer

    struct SceneEditBeginAnswer {
        BE_CLASS(SceneEditBeginAnswer)

        BE_REFLECT_FIELD TextView author;
        BE_REFLECT_FIELD TextView label;
        BE_REFLECT_FIELD TextView scene;
    };

    struct SceneEditCommitAnswer {
        BE_CLASS(SceneEditCommitAnswer)

        BE_REFLECT_FIELD bool canRedo = false;
        BE_REFLECT_FIELD bool canUndo = false;
        /// The steps the history holds after the call
        BE_REFLECT_FIELD uint64_t count = 0;
        BE_REFLECT_FIELD bool dirty = false;
        BE_REFLECT_FIELD TextView label;
        /// The number of steps that are applied
        BE_REFLECT_FIELD uint64_t position = 0;
        /// A step was recorded: the group held a command
        BE_REFLECT_FIELD bool recorded = false;
        BE_REFLECT_FIELD TextView scene;
    };

    struct SceneEditRollbackAnswer {
        BE_CLASS(SceneEditRollbackAnswer)

        BE_REFLECT_FIELD bool canRedo = false;
        BE_REFLECT_FIELD bool canUndo = false;
        BE_REFLECT_FIELD uint64_t count = 0;
        BE_REFLECT_FIELD bool dirty = false;
        /// A command no longer fitted the scene and was dropped; the rest was taken back
        BE_REFLECT_FIELD bool dropped = false;
        BE_REFLECT_FIELD TextView label;
        BE_REFLECT_FIELD uint64_t position = 0;
        /// The group held a command and it was taken back
        BE_REFLECT_FIELD bool restored = false;
        BE_REFLECT_FIELD TextView scene;
    };

}  // namespace BECore
