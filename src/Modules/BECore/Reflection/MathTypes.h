#pragma once

#include <BECore/Math/Color.h>
#include <BECore/Math/IVec2.h>
#include <BECore/Math/Mat4d.h>
#include <BECore/Math/Quat.h>
#include <BECore/Math/Quatd.h>
#include <BECore/Math/Rect.h>
#include <BECore/Math/Vec2.h>
#include <BECore/Math/Vec2d.h>
#include <BECore/Math/Vec3.h>
#include <BECore/Math/Vec3d.h>
#include <BECore/Math/Vec4.h>
#include <BECore/Math/Vec4d.h>
#include <BECore/Reflection/TypeDesc.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <cstdint>
#include <type_traits>

namespace BECore {

    /// The math types that code working by name takes and gives as one value: the reflection sees each of them as `Opaque`
    CORE_ENUM(MathType, uint8_t, Vec2, Vec3, Vec4, IVec2, Quat, Rect, Color)

    template <typename T>
    concept MathValue =
        std::is_same_v<T, Vec2> || std::is_same_v<T, Vec3> || std::is_same_v<T, Vec4> || std::is_same_v<T, IVec2> || std::is_same_v<T, Quat> || std::is_same_v<T, Rect> || std::is_same_v<T, Color>;

    /// Which math type @p type describes, or none. A type with a `TypeDesc::mathBase` is that math type here, though not to `SameType`
    [[nodiscard]] inline Optional<MathType> MathTypeOf(const TypeDesc& type) {
        if (type.kind != TypeKind::Opaque) {
            return std::nullopt;
        }
        if (type.mathBase != nullptr) {
            return MathTypeOf(*type.mathBase);
        }
        if (SameType(type, DescribeType<Vec2>())) {
            return MathType::Vec2;
        }
        if (SameType(type, DescribeType<Vec3>())) {
            return MathType::Vec3;
        }
        if (SameType(type, DescribeType<Vec4>())) {
            return MathType::Vec4;
        }
        if (SameType(type, DescribeType<IVec2>())) {
            return MathType::IVec2;
        }
        if (SameType(type, DescribeType<Quat>())) {
            return MathType::Quat;
        }
        if (SameType(type, DescribeType<Rect>())) {
            return MathType::Rect;
        }
        if (SameType(type, DescribeType<Color>())) {
            return MathType::Color;
        }
        return std::nullopt;
    }

    /**
     * @brief The name the schema gives a math value in `object`: that of `MathTypeOf`, else the double twin it is
     *
     * The double types (`Vec2d`, `Vec3d`, `Vec4d`, `Quatd`, `Mat4d`) are no `MathType`: scripts take a `MathType` as one value and cannot hold them.
     * A type with a `TypeDesc::mathBase` follows it, as in `MathTypeOf`.
     */
    [[nodiscard]] inline Optional<StringView> SchemaMathNameOf(const TypeDesc& type) {
        if (const Optional<MathType> math = MathTypeOf(type)) {
            return EnumUtils<MathType>::ToString(*math);
        }
        if (type.kind != TypeKind::Opaque) {
            return std::nullopt;
        }
        if (type.mathBase != nullptr) {
            return SchemaMathNameOf(*type.mathBase);
        }
        if (SameType(type, DescribeType<Vec2d>())) {
            return StringView("Vec2d");
        }
        if (SameType(type, DescribeType<Vec3d>())) {
            return StringView("Vec3d");
        }
        if (SameType(type, DescribeType<Vec4d>())) {
            return StringView("Vec4d");
        }
        if (SameType(type, DescribeType<Quatd>())) {
            return StringView("Quatd");
        }
        if (SameType(type, DescribeType<Mat4d>())) {
            return StringView("Mat4d");
        }
        return std::nullopt;
    }

}  // namespace BECore
