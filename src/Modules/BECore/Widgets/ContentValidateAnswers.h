#pragma once

#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Types/Types.h>
#include <BECore/Widgets/ContentFindings.h>
#include <cstdint>

namespace BECore {

    /// The answer of `content_validate`
    struct ContentValidateAnswer {
        BE_CLASS(ContentValidateAnswer)

        /// How many scenes and documents were looked at: 1 for the active scene or one document
        BE_REFLECT_FIELD uint32_t checked = 0;
        /// The id of the document that was checked, as `doc_list` spells it; `project` for a check of the whole project
        BE_REFLECT_FIELD String document;
        BE_REFLECT_FIELD uint32_t errors = 0;
        BE_REFLECT_FIELD Vector<ContentFinding> findings;
        /// There is no error; there may be warnings
        BE_REFLECT_FIELD bool ok = true;
        /// `findings` leaves some out; `errors` and `warnings` count them
        BE_REFLECT_FIELD bool truncated = false;
        BE_REFLECT_FIELD uint32_t warnings = 0;
    };

}  // namespace BECore
