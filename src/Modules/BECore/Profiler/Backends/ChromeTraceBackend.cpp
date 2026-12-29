#include "ChromeTraceBackend.h"

#include <BECore/Profiler/Alloc/AllocTracker.h>
#include <BECore/Profiler/Backends/ChromeTraceJson.h>
#include <BECore/Profiler/Profiler.h>
#include <BECore/Profiler/ProfilerClock.h>
#include <bit>
#include <cstdlib>

namespace BECore {

    namespace {

        CORE_ENUM(TraceEventType, uint8_t, Begin, End, Counter, Frame)

        constexpr size_t kMaxAllocNames = 100;
        constexpr size_t kMaxAllocSizeZones = 100;

        /// One zone's size histogram as an `allocSizes` row: the shape of the `sizes` rows of the control method zone_allocs
        void AppendAllocSizeRow(String& out, const AllocSizeStats& stats) {
            out.append("{\"zone\":");
            AppendJsonString(out, stats.ZoneLabel());
            AppendFormat(out, ",\"allocs\":{},\"buckets\":[", stats.allocs);
            bool first = true;
            for (uint32_t bucket = 0; bucket < kSizeBuckets; ++bucket) {
                if (stats.buckets[bucket] != 0) {
                    AppendFormat(out, "{}{{\"upTo\":{},\"allocs\":{}}}", first ? "" : ",", SizeBucketBound(bucket), stats.buckets[bucket]);
                    first = false;
                }
            }
            out.append("]}");
        }

    }  // namespace

    struct ChromeTraceBackend::Event {
        uint64_t ticks;
        const void* data;  // the ProfileSite of a zone, the name of a counter
        uint64_t a;        // End: allocation count; Counter: the value's bits
        uint64_t b;        // End: allocated bytes
        TraceEventType type;
    };

    struct ChromeTraceBackend::ThreadBuffer : ThreadBufferBase {
        std::atomic<uint32_t> count{0};    // events [0, count) of `session` are complete; written by the owner only
        std::atomic<uint32_t> session{0};  // written by the owner only
        Event* chunks[kMaxChunks]{};       // chunk k is set by the owner before count passes k * kChunkEvents

        /// Chunks are taken as events come
        static bool AllocateStorage() {
            return true;
        }

        void FreeStorage() {
            for (Event* chunk : chunks) {
                std::free(chunk);
            }
        }
    };

    ChromeTraceBackend::ChromeTraceBackend() : _startTicks(ProfilerClock::Now()) {}

    ChromeTraceBackend::~ChromeTraceBackend() = default;

    ChromeTraceBackend::ThreadBuffer* ChromeTraceBackend::GetSessionBuffer() {
        ThreadBuffer* buffer = _threads.GetThreadBuffer();
        if (buffer == nullptr) {
            return nullptr;
        }
        // Acquire: what WriteEvents read of the chunks happens before the next MarkTraceStart, so before the owner writes over them
        const uint32_t session = _session.load(std::memory_order_acquire);
        if (buffer->session.load(std::memory_order_relaxed) != session) {
            buffer->count.store(0, std::memory_order_relaxed);
            // Release: a reader that sees this session does not see the count of an earlier one
            buffer->session.store(session, std::memory_order_release);
        }
        return buffer;
    }

    void ChromeTraceBackend::Record(uint8_t type, const void* data, uint64_t a, uint64_t b, uint64_t ticks) {
        ThreadBuffer* buffer = GetSessionBuffer();
        if (buffer == nullptr) {
            _dropped.fetch_add(1, std::memory_order_relaxed);
            return;
        }
        const uint32_t index = buffer->count.load(std::memory_order_relaxed);
        const uint32_t chunkIndex = index / kChunkEvents;
        if (chunkIndex >= kMaxChunks) {
            _dropped.fetch_add(1, std::memory_order_relaxed);
            return;
        }
        Event*& chunk = buffer->chunks[chunkIndex];
        if (chunk == nullptr) {
            chunk = static_cast<Event*>(std::malloc(sizeof(Event) * kChunkEvents));
            if (chunk == nullptr) {
                _dropped.fetch_add(1, std::memory_order_relaxed);
                return;
            }
        }
        chunk[index % kChunkEvents] = Event{ticks, data, a, b, static_cast<TraceEventType>(type)};
        buffer->count.store(index + 1, std::memory_order_release);
    }

    uint64_t ChromeTraceBackend::BeginZone(const ProfileSite& site) {
        Record(+TraceEventType::Begin, &site, 0, 0, ProfilerClock::Now());
        return 0;
    }

    void ChromeTraceBackend::EndZone(uint64_t /*token*/, const ProfileSite& site, const ZoneAllocs& allocs) {
        Record(+TraceEventType::End, &site, allocs.count, allocs.bytes, ProfilerClock::Now());
    }

    void ChromeTraceBackend::RecordZone(const ProfileSite& site, uint64_t beginTicks, uint64_t endTicks) {
        // The thread was blocked between the two ticks, so nothing of its own lies between them and the pair nests. A full buffer drops
        // the pair as a whole: a lone E would close an outer zone early
        ThreadBuffer* buffer = GetSessionBuffer();
        if (buffer == nullptr || buffer->count.load(std::memory_order_relaxed) + 2 > kMaxEventsPerThread) {
            _dropped.fetch_add(2, std::memory_order_relaxed);
            return;
        }
        Record(+TraceEventType::Begin, &site, 0, 0, beginTicks);
        Record(+TraceEventType::End, &site, 0, 0, endTicks);
    }

    void ChromeTraceBackend::FrameMark() {
        Record(+TraceEventType::Frame, nullptr, 0, 0, ProfilerClock::Now());
    }

    void ChromeTraceBackend::Counter(const char* name, double value) {
        Record(+TraceEventType::Counter, name, std::bit_cast<uint64_t>(value), 0, ProfilerClock::Now());
    }

    void ChromeTraceBackend::SetThreadName(const char* /*name*/) {
        // The names live in Profiler (they outlive a recorder and reach the ones made later); WriteJson reads them from there
    }

    void ChromeTraceBackend::MarkTraceStart() {
        // By session number, not by time stamp: the clock ticks coarser than events follow each other. No buffer is touched here:
        // each one is emptied by its owner, which records without a lock
        std::lock_guard lock(_threads.GetMutex());  //-NoStd: profiler lock (Threading/CLAUDE.md)
        _startTicks.store(ProfilerClock::Now(), std::memory_order_relaxed);
        _session.fetch_add(1, std::memory_order_release);
    }

    uint64_t ChromeTraceBackend::GetDroppedCount() const {
        return _dropped.load(std::memory_order_relaxed);
    }

    void ChromeTraceBackend::WriteEvents(String& out, FunctionRef<void(String&)> checkpoint) const {
        constexpr int kPid = 1;
        std::lock_guard lock(_threads.GetMutex());  //-NoStd: profiler lock (Threading/CLAUDE.md), against MarkTraceStart and a buffer being registered
        const uint64_t start = _startTicks.load(std::memory_order_relaxed);
        const uint32_t session = _session.load(std::memory_order_relaxed);
        const auto timestamp = [start](uint64_t ticks) { return ticks > start ? ProfilerClock::ToNanoseconds(ticks - start) / ProfilerClock::kNanosecondsPerMicrosecond : 0.0; };

        out.append("{\"traceEvents\":[");
        bool first = true;
        // The previous event is complete when the next one begins, so this is where the caller may take `out` away
        const auto beginEvent = [&out, &first, checkpoint] {
            checkpoint(out);
            out.append(first ? "\n" : ",\n");
            first = false;
        };

        Vector<const ProfileSite*> open;
        const uint32_t bufferCount = _threads.GetCount();
        for (uint32_t i = 0; i < bufferCount; ++i) {
            const ThreadBuffer& buffer = _threads[i];
            const uint32_t tid = buffer.threadId;

            if (const char* name = Profiler::GetThreadName(tid)) {
                beginEvent();
                AppendThreadNameEvent(out, kPid, tid, name);
                if (const uint32_t sortIndex = Profiler::GetThreadSortIndex(tid); sortIndex != Profiler::kNoSortIndex) {
                    beginEvent();
                    AppendThreadSortIndexEvent(out, kPid, tid, sortIndex);
                }
            }

            open.clear();
            double lastTs = 0.0;
            // A buffer of an earlier session holds nothing of this one, and its owner may be writing over it right now
            const bool inSession = buffer.session.load(std::memory_order_acquire) == session;
            const uint32_t count = inSession ? buffer.count.load(std::memory_order_acquire) : 0;
            for (uint32_t index = 0; index < count; ++index) {
                const Event& event = buffer.chunks[index / kChunkEvents][index % kChunkEvents];
                const double ts = timestamp(event.ticks);
                lastTs = ts;
                switch (event.type) {
                    case TraceEventType::Begin: {
                        const auto* site = static_cast<const ProfileSite*>(event.data);
                        open.push_back(site);
                        beginEvent();
                        AppendZoneBeginEvent(out, kPid, tid, ts, *site);
                        break;
                    }
                    case TraceEventType::End:
                        if (open.empty()) {
                            break;  // its Begin was before the start of the trace
                        }
                        open.pop_back();
                        beginEvent();
                        AppendZoneEndEvent(out, kPid, tid, ts, event.a, event.b);
                        break;
                    case TraceEventType::Counter:
                        beginEvent();
                        out.append("{\"name\":");
                        AppendJsonString(out, static_cast<const char*>(event.data));
                        AppendFormat(out, ",\"ph\":\"C\",\"pid\":{},\"tid\":{},\"ts\":{:.3f},\"args\":{{\"value\":{}}}}}", kPid, tid, ts, std::bit_cast<double>(event.a));
                        break;
                    case TraceEventType::Frame:
                        beginEvent();
                        AppendFormat(out, "{{\"name\":\"Frame\",\"ph\":\"i\",\"s\":\"g\",\"pid\":{},\"tid\":{},\"ts\":{:.3f}}}", kPid, tid, ts);
                        break;
                }
            }
            // Zones still running (a dump in the middle of the run) end at the thread's last event, so every B has its E
            for (size_t k = 0; k < open.size(); ++k) {
                beginEvent();
                AppendFormat(out, "{{\"ph\":\"E\",\"pid\":{},\"tid\":{},\"ts\":{:.3f}}}", kPid, tid, lastTs);
            }
        }

        AppendFormat(out, "\n],\"displayTimeUnit\":\"ms\",\"otherData\":{{\"dropped\":{}", GetDroppedCount());
        if constexpr (BE_PROFILER_ALLOC != 0) {
            out.append(",\"allocNames\":[");
            size_t written = 0;
            for (const AllocSiteStats& stats : AllocTracker::GetNameStats()) {
                if (written == kMaxAllocNames) {
                    break;
                }
                checkpoint(out);
                out.append(written++ == 0 ? "\n{\"zone\":" : ",\n{\"zone\":");
                AppendJsonString(out, stats.ZoneLabel());
                out.append(",\"name\":");
                AppendJsonString(out, stats.NameLabel());
                AppendFormat(out, ",\"allocs\":{},\"bytes\":{}}}", stats.count, stats.bytes);
            }
            out.append("],\"allocSizes\":[");
            written = 0;
            for (const AllocSizeStats& stats : AllocTracker::GetSizeStats()) {
                if (written == kMaxAllocSizeZones) {
                    break;
                }
                checkpoint(out);
                out.append(written++ == 0 ? "\n" : ",\n");
                AppendAllocSizeRow(out, stats);
            }
            out.append("]");
        }
        out.append("}}\n");
    }

    String ChromeTraceBackend::WriteJson() const {
        String out;
        WriteEvents(out, [](String&) {});
        return out;
    }

    std::expected<void, String> ChromeTraceBackend::WriteFile(StringView path) const {
        // Its own zone so that what the write allocates (the reader's tables) is named; the zone's E is written after the file, so inside it the zone
        // is open and ends at its thread's last event
        BE_PROFILE_SCOPE("Trace write");
        auto file = TraceFileWriter::Open(path);
        if (!file) {
            return std::unexpected(std::move(file.error()));
        }
        String out;
        out.reserve(kWriteChunkBytes + kLongestEventBytes);
        WriteEvents(out, [&file](String& text) {
            if (text.size() >= kWriteChunkBytes) {
                file->Write(text);
                text.clear();
            }
        });
        file->Write(out);
        return file->Close();
    }

}  // namespace BECore
