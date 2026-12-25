#pragma once

#include <BECore/Profiler/IProfilerBackend.h>
#include <BECore/Profiler/Profiler.h>
#include <BECore/Profiler/Ring/FrameRingBackend.h>
#include <BECore/Profiler/Ring/RingSnapshot.h>
#include <BECore/Types/Types.h>
#include <cstddef>
#include <mutex>

namespace BECore::Tests {

    /// Leaves the process with no backend and the ring off, whatever the test did. It stops the
    /// primary backend, so declare it after every backend the test installs (locals die in reverse)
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
