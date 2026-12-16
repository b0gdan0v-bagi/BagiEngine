#pragma once

#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Types/Types.h>

namespace BECore::Tests {

    /// The fields of the Export panel a long row's `watch` reads, as a source object of a fixture panel
    struct EditorLongRowProbe {
        BE_CLASS(EditorLongRowProbe)

        BE_REFLECT_FIELD String status;
        BE_REFLECT_FIELD String countsText;
        BE_REFLECT_FIELD bool canCancel = false;
    };

}  // namespace BECore::Tests
