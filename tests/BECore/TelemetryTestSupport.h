#pragma once

#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Telemetry/Telemetry.h>
#include <BECore/Types/Types.h>
#include <chrono>
#include <cstdint>

// The codegen of this header is included by TelemetryTest.cpp alone: it holds definitions, so a second include would not link

namespace BECore::Tests {

    struct TelemetryTestLevel {
        BE_EVENT(TelemetryTestLevel)
        BE_REFLECT_FIELD int32_t level = 0;
        BE_REFLECT_FIELD String name;
    };

    /// A clock a test moves by hand; it outlives the channel that reads it
    struct TelemetryTestClock {
        Telemetry::Clock::time_point now{std::chrono::hours(1)};

        void Advance(std::chrono::milliseconds step) {
            now += step;
        }
    };

    inline TelemetryOptions MakeTelemetryOptions(TelemetryTestClock& clock, const TelemetryLimits& limits = {}) {
        return TelemetryOptions{.app = "TestApp", .appVersion = "1.2.3", .limits = limits, .clock = [&clock] { return clock.now; }};
    }

}  // namespace BECore::Tests
