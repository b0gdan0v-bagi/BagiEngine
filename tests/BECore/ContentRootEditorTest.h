#pragma once

#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Reflection/TypeTraits.h>
#include <BECore/Types/Types.h>
#include <cstdint>

namespace BECore::RootEditorTestData {

    // Reflected test data of the content root editor tests (the `.gen.hpp` is included in ContentRootEditorTest.cpp only). Names are unique among the test headers.

    struct EdGemRule {
        BE_CLASS(EdGemRule)

        BE_REFLECT_FIELD String label;
        BE_REFLECT_FIELD int32_t weight = 0;
    };

    /// The document of the folder `gems`
    struct EdGemDoc {
        BE_CLASS(EdGemDoc, PURPOSE = sim)

        BE_REFLECT_FIELD int32_t id = 0;
        BE_REFLECT_FIELD PoolString kind;
        BE_REFLECT_FIELD Vector<EdGemRule> rules;
    };

    /// The document of the folder `levels`
    struct EdLevelDoc {
        BE_CLASS(EdLevelDoc, PURPOSE = sim)

        BE_REFLECT_FIELD int32_t limit = 0;
    };

}  // namespace BECore::RootEditorTestData
