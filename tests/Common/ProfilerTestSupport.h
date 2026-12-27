#pragma once

#include <BECore/Profiler/Backends/ChromeTraceBackend.h>
#include <BECore/Profiler/IProfilerBackend.h>
#include <BECore/Profiler/Profiler.h>
#include <BECore/Profiler/Ring/FrameRingBackend.h>
#include <BECore/Profiler/Ring/RingSnapshot.h>
#include <BECore/Types/Types.h>
#include <cstddef>
#include <mutex>

namespace BECore::Tests {

    /// Leaves the process with no backend and the ring off, whatever the test did
    class ProfilerStateGuard {
    public:
        ProfilerStateGuard() = default;
        ~ProfilerStateGuard() {
            Profiler::SetRingEnabled(false);
            Profiler::SetBackend(nullptr);
        }
        ProfilerStateGuard(const ProfilerStateGuard&) = delete;
        ProfilerStateGuard& operator=(const ProfilerStateGuard&) = delete;
    };

    /// The zones of a snapshot of @p ring, of every thread, for which @p match(thread, zone) is true; the snapshot is taken once
    template <typename TMatch>
    size_t CountRingZones(const FrameRingBackend& ring, TMatch&& match) {
        size_t count = 0;
        for (const RingThread& thread : ring.Snapshot().threads) {
            for (const ZoneRecord& zone : thread.zones) {
                count += match(thread, zone) ? 1 : 0;
            }
        }
        return count;
    }

    /// Keeps what the profiler is told: the zones that began and the counters, with the value of each, in the order they came
    class RecordingBackend final : public IProfilerBackend {
    public:
        uint64_t BeginZone(const ProfileSite& site) override {
            std::lock_guard lock(_mutex);
            _zones.emplace_back(site.name);
            return 0;
        }
        void EndZone(uint64_t /*token*/, const ProfileSite& /*site*/, const ZoneAllocs& /*allocs*/) override {}
        void FrameMark() override {}
        void Counter(const char* name, double value) override {
            std::lock_guard lock(_mutex);
            _counters.emplace_back(name, value);
        }
        void SetThreadName(const char* /*name*/) override {}

        void Clear() {
            std::lock_guard lock(_mutex);
            _zones.clear();
            _counters.clear();
        }

        [[nodiscard]] bool HasZone(const String& name) const {
            std::lock_guard lock(_mutex);
            for (const String& zone : _zones) {
                if (zone == name) {
                    return true;
                }
            }
            return false;
        }

        [[nodiscard]] bool HasCounter(const String& name) const {
            return !Values(name).empty();
        }

        /// Every value the counter @p name took, in order
        [[nodiscard]] Vector<double> Values(const String& name) const {
            std::lock_guard lock(_mutex);
            Vector<double> values;
            for (const auto& [counter, value] : _counters) {
                if (counter == name) {
                    values.push_back(value);
                }
            }
            return values;
        }

    private:
        mutable std::mutex _mutex;
        Vector<String> _zones;
        Vector<Pair<String, double>> _counters;
    };

    /// The one recording backend of the process, emptied. It is never destroyed: a worker of the TaskManager's pool may sit in a zone that began on
    /// it and ends on it later (the contract of IProfilerBackend)
    inline RecordingBackend& FreshBackend() {
        static RecordingBackend* const backend = new RecordingBackend();
        backend->Clear();
        return *backend;
    }

    /// A new recorder that is never destroyed (the contract of IProfilerBackend): a test installs no backend that dies before the process,
    /// since a worker of the TaskManager's pool may still end a zone on it. Kept in a list, so that a leak checker sees it as reachable
    template <typename TBackend>
    TBackend& NewKeptBackend() {
        static Vector<TBackend*>* const kept = new Vector<TBackend*>();
        kept->push_back(new TBackend());
        return *kept->back();
    }

    /// A recorder of the case's own: its trace holds nothing of an earlier case
    inline ChromeTraceBackend& FreshChromeBackend() {
        return NewKeptBackend<ChromeTraceBackend>();
    }

    /// One of two recorders for the cases that turn the ring on beside it, emptied of the earlier cases. Profiler keeps a fan-out for each
    /// primary it has seen beside the ring, at most Profiler::kMaxFanOuts in a process, so these cases cannot take a new recorder each. A
    /// thread may write under the id of an earlier one here, so count its zones over all threads or on the calling thread
    inline ChromeTraceBackend& RingSideBackend(size_t index = 0) {
        static ChromeTraceBackend* const recorders[] = {new ChromeTraceBackend(), new ChromeTraceBackend()};
        recorders[index]->MarkTraceStart();
        return *recorders[index];
    }

    /// A ring of the case's own, as FreshChromeBackend()
    inline FrameRingBackend& FreshRingBackend() {
        return NewKeptBackend<FrameRingBackend>();
    }

    /// Installs a backend for a scope. A worker may still be in a zone of it after the scope ends, which is safe because the
    /// backend outlives every worker (FreshBackend())
    class ScopedBackend {
    public:
        explicit ScopedBackend(IProfilerBackend& backend) {
            Profiler::SetBackend(&backend);
        }
        ~ScopedBackend() {
            Profiler::SetBackend(nullptr);
        }
        ScopedBackend(const ScopedBackend&) = delete;
        ScopedBackend& operator=(const ScopedBackend&) = delete;
    };

}  // namespace BECore::Tests
