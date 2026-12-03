#include <TaskSystem/ParallelFor.h>

namespace BECore {

    namespace {

        // The chunks of one call are two per thread: the slowest thread then holds up at most half of a thread's share
        constexpr size_t kChunksPerThread = 2;

        /// Chunk @p chunk of @p chunks over `[0, count)`: the first `count % chunks` chunks hold one index more
        void ChunkRange(size_t count, size_t chunks, size_t chunk, size_t& begin, size_t& end) {
            const size_t base = count / chunks;
            const size_t longer = count % chunks;
            begin = chunk * base + std::min(chunk, longer);
            end = begin + base + (chunk < longer ? 1 : 0);
        }

        void RunChunk(FunctionRef<void(size_t, size_t)> body, size_t begin, size_t end) {
            BE_PROFILE_SCOPE("ParallelFor chunk");
            body(begin, end);
        }

    }  // namespace

    void ParallelFor(ThreadPool& pool, size_t count, size_t minChunk, FunctionRef<void(size_t begin, size_t end)> body) {
        if (count == 0) {
            return;
        }

        const size_t workers = pool.GetThreadCount();
        const size_t chunks = std::min(count / std::max<size_t>(minChunk, 1), kChunksPerThread * (workers + 1));
        if (pool.IsInline() || workers == 0 || pool.IsStopped() || chunks < 2) {
            RunChunk(body, 0, count);
            return;
        }

        std::atomic<size_t> nextChunk{0};
        pool.RunShared(chunks - 1, [&] {
            for (size_t chunk = nextChunk.fetch_add(1, std::memory_order_relaxed); chunk < chunks; chunk = nextChunk.fetch_add(1, std::memory_order_relaxed)) {
                size_t begin = 0;
                size_t end = 0;
                ChunkRange(count, chunks, chunk, begin, end);
                RunChunk(body, begin, end);
            }
        });
    }

}  // namespace BECore
