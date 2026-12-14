#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Reflection/TypeTraits.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <cstdint>

namespace BECore::ContentRootTestData {

    // Reflected test data of the content root tests (the `.gen.hpp` is included in ContentRootTest.cpp only). Names are unique among the test headers.

    CORE_ENUM(RootGemShape, uint8_t, Round, Square)

    struct RootGemRule {
        BE_CLASS(RootGemRule)

        BE_REFLECT_FIELD String label;
        BE_REFLECT_FIELD int32_t weight = 0;
    };

    /// The document of the folder `gems`
    struct RootGemDoc {
        BE_CLASS(RootGemDoc, PURPOSE = sim)

        BE_REFLECT_FIELD int32_t id = 0;
        BE_REFLECT_FIELD PoolString kind;
        BE_REFLECT_FIELD RootGemShape shape = RootGemShape::Round;
        BE_REFLECT_FIELD Optional<int32_t> bonus;
        BE_REFLECT_FIELD Vector<RootGemRule> rules;
    };

    /// The document of the folder `levels`
    struct RootLevelDoc {
        BE_CLASS(RootLevelDoc, PURPOSE = sim)

        BE_REFLECT_FIELD String title;
        BE_REFLECT_FIELD Vector<int32_t> moves;
    };

}  // namespace BECore::ContentRootTestData
