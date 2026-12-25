#include "FrameStatsCollector.h"

#include <BECore/Memory/FrameArena.h>
#include <BECore/Profiler/ProfilerClock.h>

namespace BECore {

    namespace {

        double ToMs(uint64_t nanoseconds) {
            return static_cast<double>(nanoseconds) / ProfilerClock::kNanosecondsPerMillisecond;
        }

    }  // namespace

    Optional<double> FrameStats::FindCounter(PoolString name) const {
        for (const FrameCounter& counter : counters) {
            if (counter.name == name) {
                return counter.value;
            }
        }
        return std::nullopt;
    }

    FrameStatsCollector::FrameStatsCollector() {
        _ring.resize(kFrameHistory);
    }

    void FrameStatsCollector::SetClock(NowFn now) {
        _now = now;
    }

    uint64_t FrameStatsCollector::Now() const {
        return _now != nullptr ? _now() : static_cast<uint64_t>(ProfilerClock::ToNanoseconds(ProfilerClock::Now()));
    }

    void FrameStatsCollector::BeginFrame(bool held) {
        _open = true;
        _current = FrameStats{};
        _current.paused = held;
        _frameBegin = Now();
        _stageBegin = {};
        _inPresent = false;
        _allocsAtBegin = AllocTracker::GetTotals();
        _tagsAtBegin = AllocTracker::GetTagTotals();
    }

    void FrameStatsCollector::BeginStage(FrameStage stage) {
        if (_open) {
            _stageBegin[+stage] = Now();
            _inPresent = _inPresent || stage == FrameStage::Present;
        }
    }

    void FrameStatsCollector::EndStage(FrameStage stage) {
        if (!_open) {
            return;
        }
        const double ms = ToMs(Now() - _stageBegin[+stage]);
        _current.stageMs[+stage] += ms;
        if (stage == FrameStage::Present) {
            _inPresent = false;
        } else if (stage == FrameStage::Wait && _inPresent) {
            // The present's own end adds its whole span, the wait included
            _current.stageMs[+FrameStage::Present] -= ms;
        }
    }

    void FrameStatsCollector::SetCounter(PoolString name, double value) {
        if (!_open) {
            return;
        }
        for (FrameCounter& counter : _current.counters) {
            if (counter.name == name) {
                counter.value = value;
                return;
            }
        }
        if (_current.counters.size() < kMaxFrameCounters) {
            _current.counters.push_back({name, value});
        }
    }

    void FrameStatsCollector::SetGpuTime(double ms) {
        if (_open) {
            _current.gpuMs = ms;
        }
    }

    void FrameStatsCollector::LoopWaited() {
        if (_lastFrameEnd != 0) {
            _lastFrameEnd = Now();
        }
    }

    void FrameStatsCollector::EndFrame(const RenderCounters& draws, const AllocTotals& allocs) {
        if (!_open) {
            return;
        }
        _open = false;
        const uint64_t end = Now();
        _current.frame = ++_frames;
        _current.cpuMs = ToMs(end - _frameBegin);
        _current.frameMs = _lastFrameEnd != 0 ? ToMs(end - _lastFrameEnd) : _current.cpuMs;
        _lastFrameEnd = end;
        _current.draws = draws;
        const Array<AllocTagTotals, kMemTagCount> tags = AllocTracker::GetTagTotals();
        _current.driverAllocCount = tags[+MemTag::Driver].count - _tagsAtBegin[+MemTag::Driver].count;
        _current.driverAllocBytes = tags[+MemTag::Driver].bytes - _tagsAtBegin[+MemTag::Driver].bytes;
        // The tags are read after the totals, so a driver's thread may have added to them in between
        const auto withoutDriver = [](uint64_t all, uint64_t driver) { return all > driver ? all - driver : 0; };
        _current.allocCount = withoutDriver(allocs.count - _allocsAtBegin.count, _current.driverAllocCount);
        _current.allocBytes = withoutDriver(allocs.bytes - _allocsAtBegin.bytes, _current.driverAllocBytes);
        _current.liveBytes = allocs.liveBytes;
        for (size_t i = 0; i < kMemTagCount; ++i) {
            _current.tagAllocCount[i] = tags[i].count - _tagsAtBegin[i].count;
            _current.tagLiveBytes[i] = tags[i].liveBytes;
        }
        const ArenaTotals arenas = GetArenaTotals();
        _current.arenaUsedBytes = arenas.used;
        _current.arenaPeakBytes = arenas.peak;
        _current.arenaOverflows = arenas.overflows;
        _current.frameArenaUsedBytes = FrameArena::Get().GetBytesUsed();
        const PoolTotals pools = GetPoolTotals();
        _current.poolLiveBlocks = pools.liveBlocks;
        _current.poolPageBytes = pools.pageBytes;
        _ring[(_frames - 1) % kFrameHistory] = _current;

        BE_PROFILE_COUNTER("Draw calls", draws.drawCalls);
        BE_PROFILE_COUNTER("Primitives", draws.primitives);
        BE_PROFILE_COUNTER("Triangles", draws.triangles);
        BE_PROFILE_COUNTER("Texture switches", draws.textureSwitches);
        BE_PROFILE_COUNTER("Culled instances", draws.culledInstances);
        BE_PROFILE_COUNTER("Culled shadow instances", draws.culledShadowInstances);
        BE_PROFILE_COUNTER("Grouped instances", draws.groupedInstances);
        BE_PROFILE_COUNTER("Local lights", draws.localLights);
        BE_PROFILE_COUNTER("Dropped lights", draws.droppedLights);
        BE_PROFILE_COUNTER("Light limited instances", draws.lightLimitedInstances);
        BE_PROFILE_COUNTER("Batch breaks: texture", draws.GetBatchBreaks(BatchBreak::Texture));
        BE_PROFILE_COUNTER("Batch breaks: blend", draws.GetBatchBreaks(BatchBreak::Blend));
        BE_PROFILE_COUNTER("Batch breaks: full", draws.GetBatchBreaks(BatchBreak::Full));
        BE_PROFILE_COUNTER("Batch breaks: clip", draws.GetBatchBreaks(BatchBreak::Clip));
        BE_PROFILE_COUNTER("Batch breaks: unbatched", draws.GetBatchBreaks(BatchBreak::Unbatched));
        BE_PROFILE_COUNTER("Batch breaks: boundary", draws.GetBatchBreaks(BatchBreak::Boundary));
        BE_PROFILE_COUNTER("Batch breaks: material", draws.GetBatchBreaks(BatchBreak::Material));
        BE_PROFILE_COUNTER("Geometry upload bytes", draws.geometryUploadBytes);
        BE_PROFILE_COUNTER("Texture upload bytes", draws.textureUploadBytes);
        BE_PROFILE_COUNTER("Allocations", _current.allocCount);
        BE_PROFILE_COUNTER("Driver allocations", _current.driverAllocCount);
        BE_PROFILE_COUNTER("Live bytes", _current.liveBytes);
        if (_current.gpuMs > 0.0) {
            BE_PROFILE_COUNTER("GPU ms", _current.gpuMs);
        }
    }

    Vector<FrameStats> FrameStatsCollector::GetHistory(size_t count) const {
        Vector<FrameStats> history;
        GetHistoryInto(count, history);
        return history;
    }

    size_t FrameStatsCollector::RecentCount(size_t count) const {
        const uint64_t available = _frames < kFrameHistory ? _frames : kFrameHistory;
        return count < available ? count : static_cast<size_t>(available);
    }

    void FrameStatsCollector::GetHistoryInto(size_t count, Vector<FrameStats>& out) const {
        out.clear();
        out.reserve(RecentCount(count));
        ForEachRecent(count, [&out](const FrameStats& stats) { out.push_back(stats); });
    }

    void FrameStatsCollector::ForEachRecent(size_t count, FunctionRef<void(const FrameStats&)> fn) const {
        const uint64_t taken = RecentCount(count);
        for (uint64_t frame = _frames - taken + 1; frame <= _frames; ++frame) {
            fn(_ring[(frame - 1) % kFrameHistory]);
        }
    }

    const FrameStats* FrameStatsCollector::GetLast() const {
        return _frames == 0 ? nullptr : &_ring[(_frames - 1) % kFrameHistory];
    }

}  // namespace BECore
