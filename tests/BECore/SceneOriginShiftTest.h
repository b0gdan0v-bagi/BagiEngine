#pragma once

#include <BECore/Scene/IComponent.h>
#include <BECore/Utils/MoveOnlyFunction.h>

namespace BECore::Tests {

    /// Spatial when its field says so; @c shifted runs as the component is told of an origin shift
    class OriginProbeComponent : public IComponent {
        BE_CLASS(OriginProbeComponent)
    public:
        MoveOnlyFunction<void()> shifted;
        BE_REFLECT_FIELD bool _spatial = false;

        bool IsSpatial() const override {
            return _spatial;
        }

        void OnOriginShift(const OriginShift& /*shift*/) override {
            if (shifted) {
                shifted();
            }
        }
    };

}  // namespace BECore::Tests
