#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/RefCounted/New.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Resource/IResource.h>
#include <cstdint>

namespace BECore {

    /** @brief The heap block of a contiguous container, for GetMemoryUsage(); what its elements own is not counted. */
    template <typename TContainer>
    [[nodiscard]] uint64_t HeapBytes(const TContainer& values) {
        return values.capacity() * sizeof(typename TContainer::value_type);
    }

    /**
     * @brief A resource read from one file: the path it came from and whether the load succeeded.
     *
     * A derived class needs a `BE_CLASS` of its own: `Cast<T>()` and `GetTypeName()` go by the exact type.
     */
    class LoadedResource : public IResource {
        BE_CLASS(LoadedResource)
    public:
        ~LoadedResource() override = default;

        ResourceState GetState() const override;
        PoolString GetPath() const override;
        PoolString GetTypeName() const override = 0;

    protected:
        LoadedResource() = default;

        void MarkLoaded(PoolString path);
        void MarkFailed(PoolString path);

        /** @brief A new @p T that holds nothing but @p path and the Failed state. */
        template <typename T>
        [[nodiscard]] static IntrusivePtr<T> MakeFailed(PoolString path) {
            IntrusivePtr<T> resource = New<T>();
            LoadedResource& loaded = *resource;
            loaded.MarkFailed(path);
            return resource;
        }

    private:
        PoolString _path;
        ResourceState _state = ResourceState::Unloaded;
    };

}  // namespace BECore
