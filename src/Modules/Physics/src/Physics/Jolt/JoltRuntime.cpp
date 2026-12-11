#include "JoltRuntime.h"

// Jolt.h comes first: every other Jolt header relies on what it defines
// clang-format off
#include <Jolt/Jolt.h>
#include <Jolt/Core/Memory.h>
#include <Jolt/Core/IssueReporting.h>
#include <Jolt/Core/Factory.h>
#include <Jolt/RegisterTypes.h>
// clang-format on
#include <BECore/Memory/Immortal.h>
#include <cstdarg>
#include <cstdio>
#include <new>

#if BE_PROFILER_ALLOC
#include <BECore/Profiler/Alloc/AllocTracker.h>
#endif

#if defined(__FAST_MATH__) || defined(_M_FP_FAST)
#error "Physics must be compiled without fast math: Jolt's results would differ between builds (src/Modules/Physics/src/Physics/Jolt/CLAUDE.md)"
#endif

namespace BECore {

    namespace {

        // The free hooks get no alignment, so every aligned block is allocated and freed with this one
        constexpr std::align_val_t kAlignedBlockAlignment{64};
        static_assert(static_cast<size_t>(kAlignedBlockAlignment) >= JPH_CACHE_LINE_SIZE && static_cast<size_t>(kAlignedBlockAlignment) >= JPH_RVECTOR_ALIGNMENT);

        constexpr size_t kTraceBufferSize = 512;

        // Relaxed: the hooks run on any thread of a step and nothing orders the counters with other data
        std::atomic<uint64_t> g_liveBlocks{0};
        std::atomic<uint64_t> g_allocatedBlocks{0};
        std::atomic<uint64_t> g_allocatedBytes{0};

        void CountAllocation(size_t size) {
            g_liveBlocks.fetch_add(1, std::memory_order_relaxed);
            g_allocatedBlocks.fetch_add(1, std::memory_order_relaxed);
            g_allocatedBytes.fetch_add(size, std::memory_order_relaxed);
        }

        void* Allocate(size_t size) {
#if BE_PROFILER_ALLOC
            AllocTracker::SetNextName("jolt");
#endif
            CountAllocation(size);
            return ::operator new(size);
        }

        void Free(void* block) {
            if (block == nullptr) {
                return;
            }
            g_liveBlocks.fetch_sub(1, std::memory_order_relaxed);
            ::operator delete(block);
        }

        // The global new has no realloc, so a larger block is a new one
        void* Reallocate(void* block, size_t oldSize, size_t newSize) {
            if (block == nullptr) {
                return Allocate(newSize);
            }
            void* const grown = Allocate(newSize);
            std::memcpy(grown, block, eastl::min(oldSize, newSize));
            Free(block);
            return grown;
        }

        void* AlignedAllocate(size_t size, [[maybe_unused]] size_t alignment) {
            ASSERT(alignment <= static_cast<size_t>(kAlignedBlockAlignment), "Jolt asks for a larger alignment than its blocks get");
#if BE_PROFILER_ALLOC
            AllocTracker::SetNextName("jolt");
#endif
            CountAllocation(size);
            return ::operator new(size, kAlignedBlockAlignment);
        }

        void AlignedFree(void* block) {
            if (block == nullptr) {
                return;
            }
            g_liveBlocks.fetch_sub(1, std::memory_order_relaxed);
            ::operator delete(block, kAlignedBlockAlignment);
        }

        void OnTrace(const char* format, ...) {
            char buffer[kTraceBufferSize];
            va_list arguments;
            va_start(arguments, format);
            const int length = std::vsnprintf(buffer, sizeof(buffer), format, arguments);
            va_end(arguments);
            if (length < 0) {
                return;
            }
            StringView text(buffer, eastl::min(static_cast<size_t>(length), sizeof(buffer) - 1));
            while (!text.empty() && text.back() == '\n') {
                text.remove_suffix(1);
            }
            LOG_WARNING("[Jolt] {}", text);
        }

#ifdef JPH_ENABLE_ASSERTS
        // Jolt breaks into the debugger on true
        bool OnAssertFailed(const char* expression, const char* message, const char* file, JPH::uint line) {
#if ENGINE_ENABLE_ASSERTS
            AssertEvent::Emit(file, static_cast<int>(line), expression, message != nullptr ? message : "Jolt", AssertType::Assert);
            return false;
#else
            return true;
#endif
        }
#endif

        void SetHooks() {
            JPH::Allocate = Allocate;
            JPH::Reallocate = Reallocate;
            JPH::Free = Free;
            JPH::AlignedAllocate = AlignedAllocate;
            JPH::AlignedFree = AlignedFree;
            JPH::Trace = OnTrace;
#ifdef JPH_ENABLE_ASSERTS
            JPH::AssertFailed = OnAssertFailed;
#endif
        }

        [[maybe_unused]] const bool g_installAtStartup = (JoltRuntime::Install(), true);

    }  // namespace

    void JoltRuntime::Install() {
        [[maybe_unused]] static const bool installed = (SetHooks(), true);
    }

    void JoltRuntime::EnsureTypes() {
        struct Types {
            Types() {
                Install();
                JPH::Factory::sInstance = new JPH::Factory();
                JPH::RegisterTypes();
            }
        };
        static const Immortal<Types> types;
    }

    JoltMemoryStats JoltRuntime::GetMemoryStats() {
        return {g_liveBlocks.load(std::memory_order_relaxed), g_allocatedBlocks.load(std::memory_order_relaxed), g_allocatedBytes.load(std::memory_order_relaxed)};
    }

}  // namespace BECore
