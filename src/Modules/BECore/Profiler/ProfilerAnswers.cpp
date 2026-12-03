#include "ProfilerAnswers.h"

#include <Generated/ProfilerAnswers.gen.hpp>

namespace BECore {

    namespace {

        /// A profiler name is a literal of the program image that may be missing
        TextView TextOf(const char* text) {
            return text != nullptr ? TextView(StringView(text)) : TextView();
        }

    }  // namespace

    ProfilerAllocTotals ProfilerAllocTotals::Read(const AllocTotals& totals) {
        ProfilerAllocTotals answer;
        answer.bytes = totals.bytes;
        answer.count = totals.count;
        answer.frees = totals.frees;
        answer.largest = totals.largest;
        answer.liveBytes = totals.liveBytes;
        answer.noAllocViolations = totals.noAllocViolations;
        answer.peakLiveBytes = totals.peakLiveBytes;
        return answer;
    }

    ProfilerAllocName ProfilerAllocName::Read(const AllocSiteStats& stats) {
        ProfilerAllocName answer;
        answer.allocs = stats.count;
        answer.bytes = stats.bytes;
        answer.name = TextOf(stats.name);
        answer.zone = TextOf(stats.ZoneLabel());
        return answer;
    }

    ProfilerAllocSizes ProfilerAllocSizes::Read(const AllocSizeStats& stats) {
        ProfilerAllocSizes answer;
        answer.allocs = stats.allocs;
        answer.buckets.reserve(kSizeBuckets);
        for (uint32_t bucket = 0; bucket < kSizeBuckets; ++bucket) {
            if (stats.buckets[bucket] != 0) {
                ProfilerAllocSizeBucket row;
                row.allocs = stats.buckets[bucket];
                row.upTo = SizeBucketBound(bucket);
                answer.buckets.push_back(row);
            }
        }
        answer.zone = TextOf(stats.ZoneLabel());
        return answer;
    }

    ProfilerAllocZone ProfilerAllocZone::Read(const ZoneAllocStats& stats) {
        ProfilerAllocZone answer;
        answer.allocs = stats.count;
        answer.bytes = stats.bytes;
        answer.calls = stats.calls;
        answer.file = TextOf(stats.site->file);
        answer.line = stats.site->line;
        answer.name = TextOf(stats.site->name);
        return answer;
    }

    ProfilerArenaRow ProfilerArenaRow::Read(const ArenaStatsEntry& entry) {
        ProfilerArenaRow row;
        row.capacity = entry.capacity;
        row.chunks = entry.chunks;
        row.name = PoolString::Intern(entry.name);
        row.overflows = entry.overflows;
        row.peak = entry.peak;
        row.used = entry.used;
        return row;
    }

    ProfilerPoolRow ProfilerPoolRow::Read(const PoolStatsEntry& entry) {
        ProfilerPoolRow row;
        row.allocations = entry.allocations;
        row.blockSize = entry.blockSize;
        row.live = entry.live;
        row.name = PoolString::Intern(entry.name);
        row.pages = entry.pages;
        row.peak = entry.peak;
        return row;
    }

    ProfilerTagRow ProfilerTagRow::Read(const AllocTagTotals& totals, MemTag tag) {
        ProfilerTagRow row;
        row.count = totals.count;
        row.frees = totals.frees;
        row.liveBytes = totals.liveBytes;
        row.peakLiveBytes = totals.peakLiveBytes;
        row.tag = tag;
        return row;
    }

    ProfilerAllocTreeRow ProfilerAllocTreeRow::Read(const AllocTreeRow& row) {
        ProfilerAllocTreeRow answer;
        answer.allocs = row.count;
        answer.bytes = row.bytes;
        answer.calls = row.calls;
        answer.depth = row.depth;
        if (row.site != nullptr) {
            answer.file = TextOf(row.site->file);
            answer.line = row.site->line;
        }
        answer.name = TextOf(row.ZoneLabel());
        answer.selfAllocs = row.selfCount;
        answer.selfBytes = row.selfBytes;
        return answer;
    }

    MemoryStatsAnswer MemoryStatsAnswer::Read(const MemorySnapshot& snapshot) {
        MemoryStatsAnswer answer;
        answer.allocTracking = snapshot.allocTracking;
        answer.arenas.reserve(snapshot.arenas.size());
        for (const ArenaStatsEntry& entry : snapshot.arenas) {
            answer.arenas.push_back(ProfilerArenaRow::Read(entry));
        }
        answer.frameArenaUsed.assign(snapshot.frameArenaUsed.begin(), snapshot.frameArenaUsed.end());
        answer.framesSinceReset = snapshot.framesSinceReset;
        answer.pools.reserve(snapshot.pools.size());
        for (const PoolStatsEntry& entry : snapshot.pools) {
            answer.pools.push_back(ProfilerPoolRow::Read(entry));
        }
        answer.totals = ProfilerAllocTotals::Read(snapshot.totals);
        answer.tree.reserve(snapshot.tree.size());
        for (const AllocTreeRow& row : snapshot.tree) {
            answer.tree.push_back(ProfilerAllocTreeRow::Read(row));
        }
        answer.treeDropped = snapshot.treeDropped;
        return answer;
    }

}  // namespace BECore
