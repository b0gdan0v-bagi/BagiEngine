#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Scene/IComponent.h>
#include <BECore/Types/Types.h>
#include <cstdint>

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

    /// Loses its `lost` at every load while `isLossy` is set. A test that sets it resets it, because other tests load every type of the factory
    class ContentLosingComponent : public IComponent {
        BE_CLASS(ContentLosingComponent)
    public:
        static inline bool isLossy = false;

        BE_REFLECT_FIELD int32_t kept = 0;
        BE_REFLECT_FIELD int32_t lost = 0;

        void Initialize() override {
            if (isLossy) {
                lost = 0;
            }
        }
    };

}  // namespace BECore::Tests
