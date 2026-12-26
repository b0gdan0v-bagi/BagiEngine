#pragma once

#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/RefCounted/RefCounted.h>
#include <BECore/Types/Types.h>
#include <CoreWebGpu/WebGpuObjects.h>
#include <cstdint>

namespace BECore {

    /// What the timestamps of one frame go through. The browser holds a reference while it maps, so it may outlive its timer
    class WebGpuTimerSlot : public RefCounted {
    public:
        WebGpuQuerySetPtr queries;
        /// What the queries are resolved into, which cannot be mapped itself
        WebGpuBufferPtr resolved;
        WebGpuBufferPtr read;
        /// The queries of the frame in it
        uint32_t queryCount = 0;
        /// The browser's answer to the map: whether it gave the memory; empty while it has not answered
        Optional<bool> mapped;
    };

    /**
     * The GPU time of the frames of a page (the feature timestamp-query): from the begin of a frame's first render pass to the end of its
     * last. Which pass is the last is not known when it begins (off screen there is no canvas pass), so every pass writes its two timestamps
     * and the span is taken over all of them. A ring of slots, so no frame waits for the GPU: the browser maps a copy from its own loop,
     * frames later. On a device without the feature it does nothing. Main thread only.
     */
    class WebGpuFrameTimer {
    public:
        /// Makes the ring on @p device, or says once that the device has no timestamps
        void Create(WGPUDevice device);
        /// Drops the ring, maps still pending included. Safe to repeat
        void Destroy();
        /// Whether Create() found a device with timestamps
        [[nodiscard]] bool IsAvailable() const {
            return static_cast<bool>(_slots[0]);
        }

        /// A new frame; it goes unmeasured while every slot still waits for its answer
        void BeginFrame();
        /// The timestamps of the next render pass of the frame, for its descriptor; null for a frame that is not measured. Valid until the
        /// next call
        [[nodiscard]] const WGPUPassTimestampWrites* NextPass();
        /// Records the copy of the frame's timestamps, behind its last pass
        void Resolve(WGPUCommandEncoder encoder);
        /// Asks for the timestamps of the frame, after the submit that carries the copy
        void Map();

        /// The milliseconds of the newest frame answered since the last call; nothing when none was or none of them gave a span
        [[nodiscard]] Optional<double> Take();

        /// The milliseconds from the earliest begin to the latest end in @p times, a begin and an end per pass, of those from @p floor on.
        /// @p floor is the begin of the newest span taken and moves with it
        [[nodiscard]] static Optional<double> SpanOf(Span<const uint64_t> times, uint64_t& floor);

    private:
        /// The frames that may be in flight at once
        static constexpr size_t kSlotCount = 4;
        /// The passes of a frame with timestamps of their own; a later one writes over the last of them, so the span still reaches it
        static constexpr uint32_t kPassCount = 64;
        static constexpr uint32_t kQueryCount = kPassCount * 2;

        [[nodiscard]] WebGpuTimerSlot& RecordingSlot() {
            return *_slots[(_first + _pending) % kSlotCount];
        }
        [[nodiscard]] Optional<double> ReadSpan(const WebGpuTimerSlot& slot);

        /// Empty on a device without the feature
        Array<IntrusivePtr<WebGpuTimerSlot>, kSlotCount> _slots;
        /// The oldest slot that waits for its answer, and how many do
        size_t _first = 0;
        size_t _pending = 0;
        WGPUPassTimestampWrites _writes = WGPU_PASS_TIMESTAMP_WRITES_INIT;
        /// The passes of the recording frame so far
        uint32_t _passes = 0;
        /// The begin of the newest span taken: a query holding an older time was not written by its frame
        uint64_t _floor = 0;
        bool _measuring = false;
    };

}  // namespace BECore
