#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Reflection/TypeTraits.h>
#include <BECore/Types/Types.h>
#include <cstdint>

namespace BECore::RootCookTestData {

    // Reflected test data of the content root cook tests (the `.gen.hpp` is included in ContentRootCookTest.cpp only). Names are unique among the test headers.

    struct CookGemRule {
        BE_CLASS(CookGemRule)

        BE_REFLECT_FIELD String label;
        BE_REFLECT_FIELD int32_t weight = 0;
    };

    /// The document of the folder `gems`
    struct CookGemDoc {
        BE_CLASS(CookGemDoc, PURPOSE = sim)

        BE_REFLECT_FIELD int32_t id = 0;
        BE_REFLECT_FIELD PoolString kind;
        BE_REFLECT_FIELD Vector<CookGemRule> rules;
    };

    /// The document of the folder `levels`
    struct CookLevelDoc {
        BE_CLASS(CookLevelDoc, PURPOSE = sim)

        BE_REFLECT_FIELD String title;
        BE_REFLECT_FIELD int32_t limit = 0;
    };

}  // namespace BECore::RootCookTestData
