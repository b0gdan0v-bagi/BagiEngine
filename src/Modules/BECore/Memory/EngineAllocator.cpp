#include <BECore/Memory/EngineAllocator.h>
#include <new>

#if defined(__SANITIZE_ADDRESS__)
#define BE_ENGINE_ALLOCATOR_ASAN 1
#elif defined(__has_feature)
#if __has_feature(address_sanitizer)
#define BE_ENGINE_ALLOCATOR_ASAN 1
#endif
#endif

#if BE_PROFILER_ALLOC && EASTL_NAME_ENABLED
#include <BECore/Profiler/Alloc/AllocTracker.h>
#endif

namespace BECore {

    namespace {

        // The name exists only where EASTL_NAME_ENABLED and the tracker runs only with the option; elsewhere this is empty. Set right before
        // the operator new, whose RecordAlloc takes it (Profiler/Alloc/CLAUDE.md, "Names")
        void NameNextBlock([[maybe_unused]] const EngineAllocator& allocator) {
#if BE_PROFILER_ALLOC && EASTL_NAME_ENABLED
            AllocTracker::SetNextName(allocator.get_name());
#endif
        }

#if defined(BE_ENGINE_ALLOCATOR_ASAN)
        // ASan compares the alignment of the new with that of the delete, and EASTL does not tell deallocate() what it asked for. So every block
        // has one alignment, the largest a container of the engine holds (a cache line); a larger one is still reported at its delete
        constexpr std::align_val_t kAsanAlignment{64};
#endif

    }  // namespace

    void* EngineAllocator::allocate(size_t size, int /*flags*/) {
        NameNextBlock(*this);
#if defined(BE_ENGINE_ALLOCATOR_ASAN)
        return ::operator new[](size, kAsanAlignment);
#else
        return ::operator new[](size);
#endif
    }

    void* EngineAllocator::allocate(size_t size, size_t alignment, size_t /*offset*/, int /*flags*/) {
        NameNextBlock(*this);
#if defined(BE_ENGINE_ALLOCATOR_ASAN)
        if (alignment <= static_cast<size_t>(kAsanAlignment)) {
            return ::operator new[](size, kAsanAlignment);
        }
#endif
        if (alignment > __STDCPP_DEFAULT_NEW_ALIGNMENT__) {
            return ::operator new[](size, std::align_val_t(alignment));
        }
        return ::operator new[](size);
    }

    // The same plain delete[] for an over-aligned block as eastl::allocator uses (Utils/EASTLOperators.cpp explains why that is sound)
    void EngineAllocator::deallocate(void* ptr, size_t /*size*/) {
#if defined(BE_ENGINE_ALLOCATOR_ASAN)
        ::operator delete[](ptr, kAsanAlignment);
#else
        ::operator delete[](ptr);
#endif
    }

}  // namespace BECore
