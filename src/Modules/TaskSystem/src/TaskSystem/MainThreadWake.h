#pragma once

namespace BECore::Detail {

    /// Marks the calling thread as the one the frames run on; `TaskManager::Initialize`
    void MarkMainThread() noexcept;

    /**
     * @brief `WakeMainLoop()` unless the caller is the main thread, whose own work the loop sees at its next plan anyway.
     *
     * Before any thread was marked every caller counts as another one. Allocates nothing.
     */
    void WakeMainLoopFromOtherThread() noexcept;

}  // namespace BECore::Detail
