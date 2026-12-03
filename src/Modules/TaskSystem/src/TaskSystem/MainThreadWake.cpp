#include <BECore/Time/FrameWake.h>
#include <TaskSystem/MainThreadWake.h>

namespace BECore::Detail {

    namespace {

        thread_local bool t_isMainThread = false;

    }  // namespace

    void MarkMainThread() noexcept {
        t_isMainThread = true;
    }

    void WakeMainLoopFromOtherThread() noexcept {
        if (!t_isMainThread) {
            WakeMainLoop();
        }
    }

}  // namespace BECore::Detail
