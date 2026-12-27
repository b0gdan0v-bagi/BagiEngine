#pragma once

#include <BECore/Types/Types.h>
#include <cstddef>
#include <cstdint>

namespace BECore {

    /**
     * The GPU time of the frames of a page: a ring of TIME_ELAPSED queries of EXT_disjoint_timer_query_webgl2, one around a frame. A browser
     * answers a query no earlier than a later turn of its event loop, so a time is read some frames after its own. Without the extension,
     * and outside the browser, it does nothing. Main thread only.
     */
    class WebGlFrameTimer {
    public:
        /// Asks the current context for the extension and makes the queries; forgets those of a context that is gone without deleting them
        void Create();
        /// Ends an open query and deletes them all, while the context is current. Safe to repeat
        void Destroy();
        /// Whether Create() found the extension
        [[nodiscard]] bool IsAvailable() const {
            return _enabled;
        }

        /// Opens the query of a new frame; a frame goes unmeasured while every query still waits for its answer
        void Begin();
        void End();

        /// The milliseconds of the newest frame answered since the last call; nothing when none was, or when the browser says that the GPU
        /// was disturbed (GPU_DISJOINT), which spoils every query in flight
        [[nodiscard]] Optional<double> Take();

    private:
        /// The frames that may be in flight at once
        static constexpr size_t kQueryCount = 4;

        Array<uint32_t, kQueryCount> _queries{};
        /// The oldest query that waits for its answer, and how many do
        size_t _first = 0;
        size_t _pending = 0;
        bool _enabled = false;
        bool _open = false;
    };

}  // namespace BECore
