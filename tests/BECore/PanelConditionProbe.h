#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <cstdint>

namespace BECore::Tests {

    CORE_ENUM(ConditionProbeMode, uint8_t, Idle, Busy, Failed)

    /// The source object of the condition tests: a bool, a number, a float, a text, an enum, a pooled text and a list
    struct ConditionProbe {
        BE_CLASS(ConditionProbe)

        BE_REFLECT_FIELD bool flag = false;
        BE_REFLECT_FIELD int32_t count = 0;
        BE_REFLECT_FIELD float ratio = 0.0f;
        BE_REFLECT_FIELD String title;
        BE_REFLECT_FIELD ConditionProbeMode mode = ConditionProbeMode::Idle;
        BE_REFLECT_FIELD PoolString tag;
        BE_REFLECT_FIELD Vector<int32_t> items;
    };

}  // namespace BECore::Tests
