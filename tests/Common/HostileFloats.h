#pragma once

// The numbers every test of a time, length or rate tries: a file, a script or a client can write any of them.

#include <BECore/Time/Time.h>
#include <cmath>
#include <limits>

namespace BECore::Tests {

    struct HostileNumber {
        const char* name;
        double value;
    };

    inline const auto& HostileFloats() {
        constexpr double kDenormal = std::numeric_limits<float>::denorm_min();
        constexpr double kFloatMax = std::numeric_limits<float>::max();
        constexpr double kInfinity = std::numeric_limits<double>::infinity();
        constexpr double kTenthOfStep = Time::kDefaultFixedDeltaTime / 10.0;
        static constexpr HostileNumber kNumbers[]{
            HostileNumber{"zero", 0.0},
            HostileNumber{"denormal", kDenormal},
            HostileNumber{"1e-20", 1e-20},
            HostileNumber{"1e-9", 1e-9},
            HostileNumber{"tenth of a fixed step", kTenthOfStep},
            HostileNumber{"0.1", 0.1},
            HostileNumber{"a third", 1.0 / 3.0},
            HostileNumber{"2^24+1", 16777217.0},
            HostileNumber{"FLT_MAX", kFloatMax},
            HostileNumber{"1e39", 1e39},
            HostileNumber{"infinity", kInfinity},
            HostileNumber{"NaN", std::numeric_limits<double>::quiet_NaN()},
            HostileNumber{"-denormal", -kDenormal},
            HostileNumber{"-1e-20", -1e-20},
            HostileNumber{"-1e-9", -1e-9},
            HostileNumber{"-tenth of a fixed step", -kTenthOfStep},
            HostileNumber{"-0.1", -0.1},
            HostileNumber{"-a third", -1.0 / 3.0},
            HostileNumber{"-(2^24+1)", -16777217.0},
            HostileNumber{"-FLT_MAX", -kFloatMax},
            HostileNumber{"-1e39", -1e39},
            HostileNumber{"-infinity", -kInfinity},
        };
        return kNumbers;
    }

    /// @p value as a float; one past the range of a float is an infinity (the plain cast is undefined there)
    inline float HostileFloat(double value) {
        if (std::fabs(value) > std::numeric_limits<float>::max()) {
            return std::copysign(std::numeric_limits<float>::infinity(), static_cast<float>(std::copysign(1.0, value)));
        }
        return static_cast<float>(value);
    }

}  // namespace BECore::Tests
