#pragma once

#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Reflection/TypeTraits.h>
#include <BECore/Types/Types.h>
#include <cstdint>

namespace BECore::RootConfigTestData {

    // Reflected test data of the content root config tests (the `.gen.hpp` is included in ContentRootConfigTest.cpp only). Names are unique among the test headers.

    /// The document of the folder `gems`
    struct CfgRootGem {
        BE_CLASS(CfgRootGem, PURPOSE = sim)

        BE_REFLECT_FIELD int32_t id = 0;
        BE_REFLECT_FIELD String label;
    };

    /// The document of the folder `levels`
    struct CfgRootLevel {
        BE_CLASS(CfgRootLevel, PURPOSE = sim)

        BE_REFLECT_FIELD int32_t limit = 0;
    };

}  // namespace BECore::RootConfigTestData
