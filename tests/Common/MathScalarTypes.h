#pragma once

#include <BECore/Math/Mat4.h>
#include <BECore/Math/Mat4d.h>
#include <BECore/Math/Quat.h>
#include <BECore/Math/Quatd.h>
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
        using Mat4Type = Mat4;
        using QuatType = Quat;

        /// The error the dot of a cross product with its operand stays within
        static constexpr float kPerpendicularBound = 1e-5f;

        /// The error of a result that chains inverses, matrix products or two rotations
        static constexpr float kLooseTolerance = 1e-4f;
        /// The error of a point taken through a perspective projection and back
        static constexpr float kUnprojectTolerance = 1e-3f;
        /// Distances of a pitch from the pole, down to where the scalar cannot tell them from it
        static constexpr float kPoleDistances[] = {1e-2f, 1e-3f, 1e-4f, 1e-6f};
    };

    struct DoubleMath {
        using Scalar = double;
        using Vec3Type = Vec3d;
        using Vec4Type = Vec4d;
        using Mat4Type = Mat4d;
        using QuatType = Quatd;

        static constexpr double kPerpendicularBound = 1e-14;
        static constexpr double kUnitLengthBound = 1e-15;
        static constexpr double kLooseTolerance = 1e-10;
        static constexpr double kUnprojectTolerance = 1e-10;
        static constexpr double kPoleDistances[] = {1e-2, 1e-3, 1e-10, 1e-6};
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
