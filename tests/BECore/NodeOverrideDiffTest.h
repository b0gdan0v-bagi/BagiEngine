#pragma once

#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Types/Types.h>
#include <cstdint>

namespace BECore::Tests {

    struct OverrideProbeStats {
        BE_CLASS(OverrideProbeStats)
    public:
        BE_REFLECT_FIELD int32_t hp = 10;
        BE_REFLECT_FIELD int32_t armor = 0;
    };

    /// Shapes of a diff that no engine component has: a reflected struct held by value and a map of them
    struct OverrideProbe {
        BE_CLASS(OverrideProbe)
    public:
        BE_REFLECT_FIELD OverrideProbeStats stats;
        BE_REFLECT_FIELD HashMap<String, OverrideProbeStats> roles;
    };

}  // namespace BECore::Tests
