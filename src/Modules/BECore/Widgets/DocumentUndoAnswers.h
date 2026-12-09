#pragma once

#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Reflection/TextView.h>
#include <cstdint>

namespace BECore {

    /// The answer of `undo` and `redo` that name a document (`DocumentUndoControl.cpp`); `document` looks at the id the handler holds while it writes the answer
    struct DocumentUndoAnswer {
        BE_CLASS(DocumentUndoAnswer)

        /// The steps the history moved over, those it had to drop included
        BE_REFLECT_FIELD uint64_t applied = 0;
        BE_REFLECT_FIELD bool canRedo = false;
        BE_REFLECT_FIELD bool canUndo = false;
        /// The steps the history holds after the call
        BE_REFLECT_FIELD uint64_t count = 0;
        /// The `dirty` of the document's row after the call
        BE_REFLECT_FIELD bool dirty = false;
        BE_REFLECT_FIELD TextView document;
        /// A step no longer fitted the document and was dropped
        BE_REFLECT_FIELD bool dropped = false;
        /// The number of steps that are applied
        BE_REFLECT_FIELD uint64_t position = 0;
    };

}  // namespace BECore
