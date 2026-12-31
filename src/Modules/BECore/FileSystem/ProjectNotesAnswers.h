#pragma once

#include <BECore/Memory/ArenaAllocator.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Reflection/TextView.h>
#include <BECore/Types/Types.h>

namespace BECore {

    /// A section of `project_notes`; its views are into the text the handler holds until the answer is written
    struct ProjectNoteAnswer {
        BE_CLASS(ProjectNoteAnswer)

        BE_REFLECT_FIELD TextView text;
        BE_REFLECT_FIELD TextView title;
    };

    /// `project_notes`
    struct ProjectNotesAnswer {
        BE_CLASS(ProjectNotesAnswer)

        BE_REFLECT_FIELD TextView about;
        /// The size of the file
        BE_REFLECT_FIELD uint64_t bytes = 0;
        BE_REFLECT_FIELD uint64_t maxBytes = 0;
        BE_REFLECT_FIELD TextView path;
        BE_REFLECT_FIELD Optional<TextView> preamble;
        BE_REFLECT_FIELD ArenaVector<ProjectNoteAnswer> sections;
        BE_REFLECT_FIELD Optional<bool> truncated;
    };

    /// `project_note_write`
    struct ProjectNoteWriteAnswer {
        BE_CLASS(ProjectNoteWriteAnswer)

        BE_REFLECT_FIELD uint64_t bytes = 0;
        BE_REFLECT_FIELD uint64_t maxBytes = 0;
        BE_REFLECT_FIELD TextView path;
        BE_REFLECT_FIELD Optional<bool> removed;
        BE_REFLECT_FIELD TextView section;
        /// The titles the notes have now
        BE_REFLECT_FIELD ArenaVector<TextView> sections;
    };

}  // namespace BECore
