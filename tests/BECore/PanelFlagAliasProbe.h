#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Types/Types.h>
#include <cstdint>

namespace BECore::Tests {

    /// A view as a panel model publishes one, with the field shapes a `hasX` name stood for
    struct FlagAliasProbe {
        BE_CLASS(FlagAliasProbe)

        BE_REFLECT_FIELD bool hasKept = false;
        BE_REFLECT_FIELD String kept;
        BE_REFLECT_FIELD String error;
        BE_REFLECT_FIELD PoolString owner;
        BE_REFLECT_FIELD Vector<int32_t> rows;
        BE_REFLECT_FIELD int32_t size = 0;
        BE_REFLECT_FIELD String sizeText;
        BE_REFLECT_FIELD String note;
        BE_REFLECT_FIELD String noteText;
        BE_REFLECT_FIELD int32_t count = 0;
    };

}  // namespace BECore::Tests
