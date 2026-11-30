#pragma once

#include <BECore/Math/Vec2.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Types/Types.h>
#include <BECore/UI/UIColor.h>
#include <BECore/Utils/EnumUtils.h>
#include <cstdint>

namespace BECore::Tests {

    CORE_ENUM(CustomProbeKind, uint8_t, First, Second)

    struct CustomProbeNested {
        BE_CLASS(CustomProbeNested)

        BE_REFLECT_FIELD int32_t count = 1;
    };

    /// Fields the dispatch offers to `VisitCustom`, between fields it does not offer
    struct CustomProbe {
        BE_CLASS(CustomProbe)

        BE_REFLECT_FIELD int32_t number = 0;
        BE_REFLECT_FIELD CustomProbeKind kind = CustomProbeKind::First;
        BE_REFLECT_FIELD Vec2 offset;
        BE_REFLECT_FIELD UIColor tint;
        BE_REFLECT_FIELD CustomProbeNested nested;
        BE_REFLECT_FIELD String text;
        BE_REFLECT_FIELD Vector<Vec2> points;
        BE_REFLECT_FIELD Optional<Vec2> maybe;
    };

}  // namespace BECore::Tests
