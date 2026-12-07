#include "Box2dRuntime.h"

#include <BECore/Memory/ArenaPoison.h>
#include <BECore/Memory/Immortal.h>
#include <bit>
#include <box2d/base.h>
#include <new>

#if BE_PROFILER_ALLOC
#include <BECore/Profiler/Alloc/AllocTracker.h>
#endif

#if defined(__FAST_MATH__) || defined(_M_FP_FAST)
#error "Physics must be compiled without fast math: Box2D's results would differ between builds (src/Modules/Physics/CLAUDE.md)"
#endif

namespace BECore {

    namespace {

        // The free callback gets no alignment, so every block is allocated and freed with this one
        constexpr std::align_val_t kBlockAlignment{64};
        constexpr size_t kBlockUnit = static_cast<size_t>(kBlockAlignment);

        // Split islands and sleeping sets ask for exact counts, which lists of exact sizes would keep missing. So sizes share a class: four
        // to a power of two, none finer than a unit
        constexpr int kClassStepBits = 2;
        constexpr size_t kClassCount = static_cast<size_t>(std::numeric_limits<size_t>::digits) << kClassStepBits;

        struct SizeClass {
            size_t index = 0;
            size_t capacity = 0;
        };

        constexpr SizeClass SizeClassOf(size_t size) {
            const size_t lastUnit = (size - 1) / kBlockUnit;
            const int shift = eastl::max(static_cast<int>(std::bit_width(lastUnit)) - (kClassStepBits + 1), 0);
            const size_t step = lastUnit >> shift;
            return {(static_cast<size_t>(shift) << kClassStepBits) + step, ((step + 1) << shift) * kBlockUnit};
        }

        /// Stands in front of what Box2D gets. A free takes the class from here: a block filed by a wrong size would later be handed out short
        struct alignas(kBlockUnit) BlockHeader {
            BlockHeader* next = nullptr;  // in a free list
            size_t sizeClass = 0;
            size_t capacity = 0;  // behind the header
        };
        static_assert(sizeof(BlockHeader) == kBlockUnit, "what is behind the header keeps the alignment of the block");

        using FreeLists = Array<BlockHeader*, kClassCount>;

        // One lock: the hooks are called from the workers of a step, and different worlds step at once
        struct BlockCache {
            Mutex mutex{BE_LOCK_SITE("Box2d blocks")};
            FreeLists freeLists{};
            Box2dMemoryStats stats;
        };

        // Never destroyed: the hooks are set before main, and a world may go during the static destructors
        constinit Immortal<BlockCache> g_blocks{};

        void* Allocate(size_t size, [[maybe_unused]] int alignment) {
            ASSERT(static_cast<size_t>(alignment) <= kBlockUnit, "Box2D asks for a larger alignment than its blocks get");
            const SizeClass sizeClass = SizeClassOf(size);
            BlockCache& cache = g_blocks.value;
            BlockHeader* block = nullptr;
            {
                LockGuard lock(cache.mutex);
                Box2dMemoryStats& stats = cache.stats;
                ++stats.liveBlocks;
                stats.liveBytes += size;
                ++stats.allocatedBlocks;
                BlockHeader*& head = cache.freeLists[sizeClass.index];
                if (head != nullptr) {
                    block = head;
                    head = block->next;
                    --stats.cachedBlocks;
                    stats.cachedBytes -= block->capacity;
                } else {
                    ++stats.heapBlocks;
                }
            }
            if (block == nullptr) {
#if BE_PROFILER_ALLOC
                AllocTracker::SetNextName("box2d");
#endif
                void* const memory = ::operator new(sizeof(BlockHeader) + sizeClass.capacity, kBlockAlignment);
                block = new (memory) BlockHeader{nullptr, sizeClass.index, sizeClass.capacity};
                ArenaPoison::Poison(block + 1, block->capacity);
            }
            // Only what was asked for, so that ASan sees a write into the rest of the class
            ArenaPoison::Unpoison(block + 1, size);
            return block + 1;
        }

        void Release(const FreeLists& lists) {
            for (BlockHeader* block : lists) {
                while (block != nullptr) {
                    BlockHeader* const next = block->next;
                    ::operator delete(block, kBlockAlignment);
                    block = next;
                }
            }
        }

        void Free(void* memory, size_t size) {
            BlockHeader* const block = static_cast<BlockHeader*>(memory) - 1;
            ArenaPoison::Poison(memory, block->capacity);
            BlockCache& cache = g_blocks.value;
            Optional<FreeLists> unused;
            {
                LockGuard lock(cache.mutex);
                Box2dMemoryStats& stats = cache.stats;
                --stats.liveBlocks;
                stats.liveBytes -= size;
                block->next = cache.freeLists[block->sizeClass];
                cache.freeLists[block->sizeClass] = block;
                ++stats.cachedBlocks;
                stats.cachedBytes += block->capacity;
                // Box2D holds nothing: the last world is gone
                if (stats.liveBlocks == 0) {
                    unused = cache.freeLists;
                    cache.freeLists = {};
                    stats.cachedBlocks = 0;
                    stats.cachedBytes = 0;
                }
            }
            if (unused) {
                Release(*unused);
            }
        }

        // Box2D traps on a non-zero result
        int OnAssert([[maybe_unused]] const char* condition, [[maybe_unused]] const char* fileName, [[maybe_unused]] int lineNumber) {
#if ENGINE_ENABLE_ASSERTS
            AssertEvent::Emit(fileName, lineNumber, condition, "Box2D", AssertType::Assert);
            return 0;
#else
            return 1;
#endif
        }

        void OnLog(const char* message) {
            StringView text(message);
            while (!text.empty() && text.back() == '\n') {
                text.remove_suffix(1);
            }
            LOG_WARNING("[Box2D] {}", text);
        }

        void SetHooks() {
            b2SetAllocator(Allocate, Free);
            b2SetAssertCallback(OnAssert);
            b2SetLogCallback(OnLog);
        }

        [[maybe_unused]] const bool g_installAtStartup = (Box2dRuntime::Install(), true);

    }  // namespace

    void Box2dRuntime::Install() {
        [[maybe_unused]] static const bool installed = (SetHooks(), true);
    }

    Box2dMemoryStats Box2dRuntime::GetMemoryStats() {
        BlockCache& cache = g_blocks.value;
        LockGuard lock(cache.mutex);
        return cache.stats;
    }

}  // namespace BECore
