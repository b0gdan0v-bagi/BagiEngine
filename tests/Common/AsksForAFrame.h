#pragma once

#include <BECore/Time/FrameDemand.h>
#include <chrono>

namespace BECore::Tests {

    /// Whether what @p frame does in a frame makes the loop run another one after those it owes anyway
    template <typename TFrame>
    bool AsksForAFrame(FrameDemand& demand, TFrame&& frame, const FrameSources& sources = {}) {
        const FrameDemand::Clock::time_point now{std::chrono::hours(1)};
        for (int i = 0; i <= FrameDemand::kSettleFrames; ++i) {
            demand.BeginFrame(now);
            demand.EndFrame();
        }
        demand.BeginFrame(now);
        frame();
        demand.EndFrame();
        return demand.Plan(now, sources).kind != FramePlanKind::Sleep;
    }

}  // namespace BECore::Tests
