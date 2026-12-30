#pragma once

#include <BECore/Math/Vec3.h>
#include <BECore/Math/Vec3d.h>
#include <BECore/Math/Vec4.h>
#include <BECore/Math/Vec4d.h>
#include <gtest/gtest.h>
#include <string>
#include <type_traits>

namespace BECore::Tests {

    struct FloatMath {
        using Scalar = float;
        using Vec3Type = Vec3;
        using Vec4Type = Vec4;

        /// The error the dot of a cross product with its operand stays within
        static constexpr float kPerpendicularBound = 1e-5f;
    };

    struct DoubleMath {
        using Scalar = double;
        using Vec3Type = Vec3d;
        using Vec4Type = Vec4d;

        static constexpr double kPerpendicularBound = 1e-14;
        static constexpr double kUnitLengthBound = 1e-15;
    };

    using MathTypes = ::testing::Types<FloatMath, DoubleMath>;

    /// Names the instances of a typed suite `Float` and `Double` instead of gtest's indices
    struct MathTypeNames {
        template <typename TMath>
        static std::string GetName(int /*index*/) {  //-NoStd: the signature gtest calls
            return std::is_same_v<TMath, FloatMath> ? "Float" : "Double";
        }
    };

    /// The predicate-formatter of EXPECT_FLOAT_EQ or EXPECT_DOUBLE_EQ, so a typed case compares in the ULPs of its scalar
    template <typename TScalar>
    inline constexpr auto kScalarEq = &::testing::internal::CmpHelperFloatingPointEQ<TScalar>;

}  // namespace BECore::Tests
