#pragma once

#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Reflection/TypeTraits.h>
#include <BECore/Types/Types.h>
#include <cstddef>
#include <cstdint>

namespace BECore::MethodOutListData {

    // =========================================================================
    // Reflected test data of the out lists of CallMethod (MethodOutListTest). The names are unique among all test headers: a type is found by
    // its simple name.
    // =========================================================================

    struct OlPoint {
        BE_CLASS(OlPoint)

        BE_REFLECT_FIELD int32_t x = 0;
        BE_REFLECT_FIELD int32_t y = 0;
    };

    /// What a method found in the list it was given, at its entry
    struct OlSeen {
        size_t size = 0;
        size_t capacity = 0;
    };

    struct OlTool {
        BE_CLASS(OlTool)

        BE_REFLECT_FIELD int32_t calls = 0;

        /// Appends `count` points whose `y` is `depth`. A positive `depth` calls this method again, one less deep, after the first point
        BE_FUNCTION void Points(int32_t count, int32_t depth, Vector<OlPoint>& out);

        BE_FUNCTION int32_t Count(const Vector<int32_t>& values) {
            ++calls;
            seen = {values.size(), values.capacity()};
            return static_cast<int32_t>(values.size());
        }

        BE_FUNCTION void Change(OlPoint& point) {
            point.x = calls;
        }

        BE_FUNCTION void NotLast(Vector<int32_t>& out, int32_t value) {
            out.push_back(value);
        }

        BE_FUNCTION int32_t AlsoReturns(Vector<int32_t>& out) {
            out.push_back(calls);
            return calls;
        }

        OlSeen seen;
        /// What the call a method made of itself answered
        String inner;
    };

}  // namespace BECore::MethodOutListData
