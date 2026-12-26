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
    CORE_ENUM(MathType, uint8_t, Vec2, Vec3, Vec4, IVec2, Quat, Rect, Color, Vec2d, Vec3d, Vec4d, Quatd)

    template <typename T>
    concept MathValue = std::is_same_v<T, Vec2> || std::is_same_v<T, Vec3> || std::is_same_v<T, Vec4> || std::is_same_v<T, IVec2> || std::is_same_v<T, Quat> || std::is_same_v<T, Rect> ||
                        std::is_same_v<T, Color> || std::is_same_v<T, Vec2d> || std::is_same_v<T, Vec3d> || std::is_same_v<T, Vec4d> || std::is_same_v<T, Quatd>;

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
        if (SameType(type, DescribeType<Vec2d>())) {
            return MathType::Vec2d;
        }
        if (SameType(type, DescribeType<Vec3d>())) {
            return MathType::Vec3d;
        }
        if (SameType(type, DescribeType<Vec4d>())) {
            return MathType::Vec4d;
        }
        if (SameType(type, DescribeType<Quatd>())) {
            return MathType::Quatd;
        }
        return std::nullopt;
    }

    /// The names a property path reaches the parts of a math value by (`rotation.w`), in the order the value writes them
    [[nodiscard]] inline Span<const StringView> MathMemberNames(MathType type) {
        static constexpr Array<StringView, 4> kAxes = {"x", "y", "z", "w"};
        static constexpr Array<StringView, 4> kRect = {"x", "y", "w", "h"};
        static constexpr Array<StringView, 4> kChannels = {"r", "g", "b", "a"};
        switch (type) {
            case MathType::Vec2:
            case MathType::IVec2:
            case MathType::Vec2d:
                return {kAxes.data(), 2};
            case MathType::Vec3:
            case MathType::Vec3d:
                return {kAxes.data(), 3};
            case MathType::Vec4:
            case MathType::Quat:
            case MathType::Vec4d:
            case MathType::Quatd:
                return {kAxes.data(), kAxes.size()};
            case MathType::Rect:
                return {kRect.data(), kRect.size()};
            case MathType::Color:
                return {kChannels.data(), kChannels.size()};
        }
        return {};
    }

    /**
     * @brief The name the schema gives a math value in `object`: that of `MathTypeOf`, else `Mat4d`
     *
     * `Mat4d` is a schema name only and no script value, as `Mat4` is none. A type with a `TypeDesc::mathBase` follows it, as in `MathTypeOf`.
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
        if (SameType(type, DescribeType<Mat4d>())) {
            return StringView("Mat4d");
        }
        return std::nullopt;
    }

}  // namespace BECore
