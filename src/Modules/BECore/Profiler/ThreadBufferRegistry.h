#pragma once

#include <BECore/Profiler/Profiler.h>
#include <atomic>
#include <cstdint>
#include <cstdlib>
#include <mutex>
#include <new>
#include <thread>

namespace BECore {

    /// What a ThreadBufferRegistry sets in every buffer
    struct ThreadBufferBase {
        std::thread::id owner;
        uint32_t threadId = 0;
    };

    /**
     * @brief The per-thread buffers of one profiler recorder: a thread gets its buffer on its first event and keeps it.
     *
     * Buffers live in std::malloc memory, because recording must not enter the global operator new that ENGINE_PROFILER_ALLOC counts, and are
     * freed only with the registry, so a thread may end at any time. A published buffer never moves: a reader walks `[0, GetCount())` without the lock.
     * One registry's mutex is taken to register a buffer, and by whoever needs no buffer to appear while it reads (GetMutex).
     *
     * @tparam TBuffer derived from ThreadBufferBase, default-constructible; `bool AllocateStorage()` takes what it records into, with
     * std::malloc and leaving nothing behind on failure, and `void FreeStorage()` gives that back
     */
    template <typename TBuffer, uint32_t kMaxBuffers>
    class ThreadBufferRegistry {
    public:
        ThreadBufferRegistry() : _id(_nextId.fetch_add(1, std::memory_order_relaxed)) {}

        ~ThreadBufferRegistry() {
            const uint32_t count = GetCount();
            for (uint32_t i = 0; i < count; ++i) {
                TBuffer* buffer = _buffers[i];
                buffer->FreeStorage();
                buffer->~TBuffer();
                std::free(buffer);
            }
        }

        ThreadBufferRegistry(const ThreadBufferRegistry&) = delete;
        ThreadBufferRegistry& operator=(const ThreadBufferRegistry&) = delete;

        /// The calling thread's buffer; nullptr when there are kMaxBuffers already or memory ran out
        [[nodiscard]] TBuffer* GetThreadBuffer() {
            if (t_cachedRegistry == _id) {
                return t_cachedBuffer;
            }

            const std::thread::id self = std::this_thread::get_id();
            std::lock_guard lock(_mutex);  //-NoStd: profiler lock (Threading/CLAUDE.md)
            TBuffer* found = nullptr;
            const uint32_t count = _count.load(std::memory_order_relaxed);
            for (uint32_t i = 0; i < count && found == nullptr; ++i) {
                if (_buffers[i]->owner == self) {
                    found = _buffers[i];
                }
            }
            if (found == nullptr) {
                if (count == kMaxBuffers) {
                    return nullptr;
                }
                void* memory = std::malloc(sizeof(TBuffer));
                if (memory == nullptr) {
                    return nullptr;
                }
                found = new (memory) TBuffer();
                if (!found->AllocateStorage()) {
                    found->~TBuffer();
                    std::free(memory);
                    return nullptr;
                }
                found->owner = self;
                found->threadId = Profiler::CurrentThreadId();
                _buffers[count] = found;
                _count.store(count + 1, std::memory_order_release);
            }
            t_cachedRegistry = _id;
            t_cachedBuffer = found;
            return found;
        }

        [[nodiscard]] uint32_t GetCount() const {
            return _count.load(std::memory_order_acquire);
        }

        /// @p index below GetCount()
        [[nodiscard]] TBuffer& operator[](uint32_t index) const {
            return *_buffers[index];
        }

        /// While it is held no buffer is registered; a recording thread takes it only for its first event
        [[nodiscard]] std::mutex& GetMutex() const {  //-NoStd: the profiler cannot profile itself (Threading/CLAUDE.md)
            return _mutex;
        }

    private:
        // The ids tell the registries apart, so a thread can cache its buffer of the last one it wrote to
        static inline constinit std::atomic<uint64_t> _nextId{1};
        static inline constinit thread_local uint64_t t_cachedRegistry = 0;
        static inline constinit thread_local TBuffer* t_cachedBuffer = nullptr;

        const uint64_t _id;
        //-NoStd: the profiler cannot profile itself (Threading/CLAUDE.md)
        mutable std::mutex _mutex;
        TBuffer* _buffers[kMaxBuffers]{};
        std::atomic<uint32_t> _count{0};
    };

}  // namespace BECore
