#pragma once

#include <BECore/Math/Mat4d.h>
#include <BECore/Math/Quatd.h>
#include <BECore/Math/Vec2d.h>
#include <BECore/Math/Vec3d.h>
#include <BECore/Math/Vec4d.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Scene/IComponent.h>
#include <BECore/Types/Types.h>

namespace BECore::DoubleMathControlData {

    // =========================================================================
    // Reflected test data of DoubleMathControlTest. The .gen.hpp is generated from this header and included in that .cpp only.
    // The names are unique among all test headers: a type is found by its simple name.
    // =========================================================================

    /// One field of each double type and the shapes around them that a content file or an answer holds
    struct DblControlFields {
        BE_CLASS(DblControlFields)

        BE_REFLECT_FIELD Vec2d planar;
        BE_REFLECT_FIELD Vec3d position;
        BE_REFLECT_FIELD Vec4d tint;
        BE_REFLECT_FIELD Quatd rotation;
        BE_REFLECT_FIELD Mat4d transform;
        BE_REFLECT_FIELD Optional<Vec3d> maybePosition;
        BE_REFLECT_FIELD Vector<Vec2d> outline;
    };

    /// A component a client of the scene control sets double fields of
    class DblControlComponent : public IComponent {
        BE_CLASS(DblControlComponent)
    public:
        BE_REFLECT_FIELD Vec3d position;
        BE_REFLECT_FIELD Quatd rotation;
        BE_REFLECT_FIELD Mat4d transform;

        bool HasOnDraw() const override {
            return false;
        }
    };

}  // namespace BECore::DoubleMathControlData
