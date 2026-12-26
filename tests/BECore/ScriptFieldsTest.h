#pragma once

#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Reflection/TypeTraits.h>
#include <BECore/Scripting/ScriptFields.h>
#include <cstdint>

namespace BECore::ScriptFieldsTestData {

    /// Reflected test data: an owner of script field values, as a component is. The .gen.hpp is included in ScriptFieldsTest.cpp only
    struct ScriptFieldHolder {
        BE_CLASS(ScriptFieldHolder)

        BE_REFLECT_FIELD ScriptFieldValues values;
        /// Read after `values`, so a list that reads past its end shows
        BE_REFLECT_FIELD int32_t after = 0;
    };

}  // namespace BECore::ScriptFieldsTestData
