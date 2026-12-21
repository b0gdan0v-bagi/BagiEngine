#pragma once

#include <BECore/Math/Mat4d.h>
#include <BECore/Math/Quatd.h>
#include <BECore/Math/Vec2d.h>
#include <BECore/Math/Vec3.h>
#include <BECore/Math/Vec3d.h>
#include <BECore/Math/Vec4d.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Types/Types.h>

namespace BECore::DoubleMathTestData {

    // =========================================================================
    // Reflected test data of DoubleMathSerializationTest. The .gen.hpp is generated from this header and included in that .cpp only.
    // The names are unique among all test headers: a type is found by its simple name.
    // =========================================================================

    /// One field of each double type, and a list of them: the shapes a content file or a save holds
    struct DblMathHolder {
        BE_CLASS(DblMathHolder)

        BE_REFLECT_FIELD Vec2d planar;
        BE_REFLECT_FIELD Vec3d position;
        BE_REFLECT_FIELD Vec4d tint;
        BE_REFLECT_FIELD Quatd rotation;
        BE_REFLECT_FIELD Mat4d transform;
        BE_REFLECT_FIELD Vector<Vec3d> path;
    };

    /// The two twins of one field name: the same layout but for the type of the field
    struct DblMathFloatField {
        BE_CLASS(DblMathFloatField)

        BE_REFLECT_FIELD Vec3 position;
    };

    struct DblMathDoubleField {
        BE_CLASS(DblMathDoubleField)

        BE_REFLECT_FIELD Vec3d position;
    };

}  // namespace BECore::DoubleMathTestData
