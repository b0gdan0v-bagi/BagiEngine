#include "Box2dRuntime.h"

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

        constinit std::atomic<uint64_t> g_liveBlocks{0};
        constinit std::atomic<uint64_t> g_liveBytes{0};
        constinit std::atomic<uint64_t> g_allocatedBlocks{0};

        void* Allocate(size_t size, [[maybe_unused]] int alignment) {
            ASSERT(static_cast<size_t>(alignment) <= static_cast<size_t>(kBlockAlignment), "Box2D asks for a larger alignment than its blocks get");
            g_liveBlocks.fetch_add(1, std::memory_order_relaxed);
            g_liveBytes.fetch_add(size, std::memory_order_relaxed);
            g_allocatedBlocks.fetch_add(1, std::memory_order_relaxed);
#if BE_PROFILER_ALLOC
            AllocTracker::SetNextName("box2d");
#endif
            return ::operator new(size, kBlockAlignment);
        }

        void Free(void* block, size_t size) {
            g_liveBlocks.fetch_sub(1, std::memory_order_relaxed);
            g_liveBytes.fetch_sub(size, std::memory_order_relaxed);
            ::operator delete(block, kBlockAlignment);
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
        return {g_liveBlocks.load(std::memory_order_relaxed), g_liveBytes.load(std::memory_order_relaxed), g_allocatedBlocks.load(std::memory_order_relaxed)};
    }

}  // namespace BECore
