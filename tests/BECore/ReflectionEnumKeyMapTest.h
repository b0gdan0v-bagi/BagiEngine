#pragma once

#include <BECore/Reflection/TypeTraits.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <cstdint>

namespace BECore::Tests::EnumKeyMapData {

    // Reflected test data of ReflectionEnumKeyMapTest; the .gen.hpp is included in its .cpp only

    CORE_ENUM(EnumKeyElement, uint8_t, Fire, Frost, Storm)

    struct EnumKeyMaps {
        BE_CLASS(EnumKeyMaps)

        BE_REFLECT_FIELD HashMap<EnumKeyElement, int32_t> hashed;
        BE_REFLECT_FIELD FixedHashMap<EnumKeyElement, int32_t, 3> fixed;
        BE_REFLECT_FIELD Map<EnumKeyElement, String> ordered;
    };

}  // namespace BECore::Tests::EnumKeyMapData
