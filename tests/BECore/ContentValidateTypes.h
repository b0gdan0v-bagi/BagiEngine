#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Types/Types.h>

namespace BECore::Tests {

    /// A value a reference check has to reach through a list or an optional
    struct ContentProbePart {
        BE_CLASS(ContentProbePart)

        BE_REFLECT_FIELD BE_FIELD_ATTRS(asset(Texture)) String texture;
    };

    /// Reference fields in places no engine type has them. Its generated code is included by ContentValidateTest.cpp
    struct ContentProbe {
        BE_CLASS(ContentProbe)

        BE_REFLECT_FIELD Vector<ContentProbePart> parts;
        BE_REFLECT_FIELD Optional<ContentProbePart> spare;
        BE_REFLECT_FIELD BE_FIELD_ATTRS(hidden, drawer(sprite)) PoolString secret;
    };

}  // namespace BECore::Tests
