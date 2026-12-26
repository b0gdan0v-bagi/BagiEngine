#pragma once

#include <BECore/Math/Vec3.h>
#include <BECore/Math/Vec3d.h>
#include <BECore/Scene/IComponent.h>

namespace BECore::Tests {

    /// Vector fields the engine's components have none of: one of doubles and one held in a `range`
    class VectorProbeComponent : public IComponent {
        BE_CLASS(VectorProbeComponent)
    public:
        VectorProbeComponent() = default;
        ~VectorProbeComponent() override = default;

        BE_REFLECT_FIELD Vec3d _wide;
        BE_REFLECT_FIELD BE_FIELD_ATTRS(range(-10, 10)) Vec3 _bounded;
    };

}  // namespace BECore::Tests
