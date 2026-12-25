#include "WebGpuFrameTimer.h"

#include <BECore/Logger/LogEvent.h>

namespace BECore {

    namespace {

        constexpr double kNanosecondsPerMillisecond = 1.0e6;

        void OnTimestampsMapped(WGPUMapAsyncStatus status, WGPUStringView /*message*/, void* slot, void* /*unused*/) {
            const IntrusivePtr<WebGpuTimerSlot> self(static_cast<WebGpuTimerSlot*>(slot), kAdoptRef);
            self->mapped = status == WGPUMapAsyncStatus_Success;
        }

        WebGpuBufferPtr CreateTimestampBuffer(WGPUDevice device, WGPUBufferUsage usage, uint64_t size) {
            WGPUBufferDescriptor descriptor = WGPU_BUFFER_DESCRIPTOR_INIT;
            descriptor.usage = usage;
            descriptor.size = size;
            return WebGpuBufferPtr(wgpuDeviceCreateBuffer(device, &descriptor));
        }

    }  // namespace

    void WebGpuFrameTimer::Create(WGPUDevice device) {
        *this = {};
        if (!wgpuDeviceHasFeature(device, WGPUFeatureName_TimestampQuery)) {
            LOG_INFO("WebGpuRendererBackend: the device has no timestamp-query, so no GPU time");
            return;
        }
        WGPUQuerySetDescriptor queries = WGPU_QUERY_SET_DESCRIPTOR_INIT;
        queries.type = WGPUQueryType_Timestamp;
        queries.count = kQueryCount;
        constexpr uint64_t kBytes = kQueryCount * sizeof(uint64_t);
        for (IntrusivePtr<WebGpuTimerSlot>& slot : _slots) {
            slot = New<WebGpuTimerSlot>();
            slot->queries.reset(wgpuDeviceCreateQuerySet(device, &queries));
            slot->resolved = CreateTimestampBuffer(device, WGPUBufferUsage_QueryResolve | WGPUBufferUsage_CopySrc, kBytes);
            slot->read = CreateTimestampBuffer(device, WGPUBufferUsage_MapRead | WGPUBufferUsage_CopyDst, kBytes);
        }
    }

    void WebGpuFrameTimer::Destroy() {
        *this = {};
    }

    void WebGpuFrameTimer::BeginFrame() {
        _measuring = _slots.front() && _pending < kSlotCount;
        _passes = 0;
    }

    const WGPUPassTimestampWrites* WebGpuFrameTimer::NextPass() {
        if (!_measuring) {
            return nullptr;
        }
        // Both indices always: the port hands WGPU_QUERY_SET_INDEX_UNDEFINED to the browser as a number
        const uint32_t pair = std::min(_passes, kPassCount - 1);
        _writes.querySet = RecordingSlot().queries.get();
        _writes.beginningOfPassWriteIndex = 2 * pair;
        _writes.endOfPassWriteIndex = 2 * pair + 1;
        ++_passes;
        return &_writes;
    }

    void WebGpuFrameTimer::Resolve(WGPUCommandEncoder encoder) {
        if (!_measuring || _passes == 0) {
            return;
        }
        WebGpuTimerSlot& slot = RecordingSlot();
        slot.queryCount = 2 * std::min(_passes, kPassCount);
        wgpuCommandEncoderResolveQuerySet(encoder, slot.queries.get(), 0, slot.queryCount, slot.resolved.get(), 0);
        wgpuCommandEncoderCopyBufferToBuffer(encoder, slot.resolved.get(), 0, slot.read.get(), 0, slot.queryCount * sizeof(uint64_t));
    }

    void WebGpuFrameTimer::Map() {
        if (!std::exchange(_measuring, false) || _passes == 0) {
            return;
        }
        WebGpuTimerSlot& slot = RecordingSlot();
        slot.mapped.reset();
        WGPUBufferMapCallbackInfo callback = WGPU_BUFFER_MAP_CALLBACK_INFO_INIT;
        callback.mode = WGPUCallbackMode_AllowSpontaneous;
        callback.callback = &OnTimestampsMapped;
        callback.userdata1 = IntrusivePtr<WebGpuTimerSlot>(&slot).Detach();
        wgpuBufferMapAsync(slot.read.get(), WGPUMapMode_Read, 0, slot.queryCount * sizeof(uint64_t), callback);
        ++_pending;
    }

    Optional<double> WebGpuFrameTimer::Take() {
        Optional<double> newest;
        while (_pending > 0) {
            const WebGpuTimerSlot& slot = *_slots[_first];
            if (!slot.mapped) {
                break;
            }
            if (*slot.mapped) {
                if (const Optional<double> span = ReadSpan(slot)) {
                    newest = span;
                }
            }
            wgpuBufferUnmap(slot.read.get());
            _first = (_first + 1) % kSlotCount;
            --_pending;
        }
        return newest;
    }

    Optional<double> WebGpuFrameTimer::ReadSpan(const WebGpuTimerSlot& slot) {
        Array<uint64_t, kQueryCount> times{};
        // Into memory of ours: a mapped range would be one the port allocates every frame
        if (wgpuBufferReadMappedRange(slot.read.get(), 0, times.data(), slot.queryCount * sizeof(uint64_t)) != WGPUStatus_Success) {
            return std::nullopt;
        }
        return SpanOf({times.data(), slot.queryCount}, _floor);
    }

    Optional<double> WebGpuFrameTimer::SpanOf(Span<const uint64_t> times, uint64_t& floor) {
        // A query its pass did not write (Metal may give an empty pass no timestamp) holds a zero or what an older frame left in it
        uint64_t begin = std::numeric_limits<uint64_t>::max();
        uint64_t end = 0;
        bool olderSeen = false;
        for (size_t query = 0; query < times.size(); ++query) {
            const uint64_t time = times[query];
            if (time == 0) {
                continue;
            }
            if (time < floor) {
                olderSeen = true;
            } else if (query % 2 == 0) {  // a pass's begin, its end is the next query
                begin = std::min(begin, time);
            } else {
                end = std::max(end, time);
            }
        }
        if (end <= begin) {
            // The GPU's clock may start again, and then every later time is below the floor. A frame with no query written says nothing of that
            if (olderSeen) {
                floor = 0;
            }
            return std::nullopt;
        }
        floor = begin;
        return static_cast<double>(end - begin) / kNanosecondsPerMillisecond;
    }

}  // namespace BECore
