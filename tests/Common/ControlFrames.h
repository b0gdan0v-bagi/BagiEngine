#pragma once

// The frames of the application loop for a test that drives a ControlService itself

#include <BECore/Control/ControlService.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Time/PlayPause.h>
#include <BECore/Time/Time.h>
#include <Common/ControlTestSupport.h>

namespace BECore::Tests {

    /// The game time of a frame of the real clock; exact in binary
    inline constexpr double kRealFrameSeconds = 1.0 / 64;

    /// A loop that does not end would hang the test run
    inline constexpr int kFrameLoopGuard = 1000;

    /// The application loop of the manual clock: a frame runs while a step is due. Returns how many ran
    inline int RunDueFrames(ControlService& service) {
        int frames = 0;
        while (service.IsStepDue() && frames < kFrameLoopGuard) {
            CoreManager::GetTime().Advance(service.GetStepSeconds());
            service.Drain();
            service.EndFrame();
            ++frames;
        }
        return frames;
    }

    /// The application loop over a pause: a frame is decided by the pause, the clock follows it, the requests run in it. Ends once @p responses holds @p answers answers or the
    /// guard stops it; returns the kind of every frame that ran. Without the manual clock a frame runs every pass, with it only while a step is due
    inline Vector<FrameKind> RunFramesUntilAnswered(ControlService& service, PlayPause& pause, const Vector<ControlReply>& responses, size_t answers) {
        Vector<FrameKind> kinds;
        while (responses.size() < answers && static_cast<int>(kinds.size()) < kFrameLoopGuard) {
            if (service.IsManualClock() && !pause.IsStepDue()) {
                service.Drain();  // the idle cycle
                if (!pause.IsStepDue()) {
                    break;
                }
            }
            const FrameDecision frame = pause.BeginFrame();
            switch (frame.kind) {
                case FrameKind::Running:
                    CoreManager::GetTime().Advance(kRealFrameSeconds);
                    break;
                case FrameKind::Stepped:
                    CoreManager::GetTime().Advance(frame.seconds);
                    break;
                case FrameKind::Held:
                    CoreManager::GetTime().Hold();
                    break;
            }
            kinds.push_back(frame.kind);
            service.Drain();
            service.EndFrame();
        }
        return kinds;
    }

}  // namespace BECore::Tests
