#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/PoolString/PoolStringMap.h>
#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Resource/ResourceRequest.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/FunctionRef.h>
#include <cstddef>
#include <cstdint>

namespace BECore {

    class ResourceManager;

    /**
     * @brief A named list of assets of any type that loads in the background and is released together. Main thread only.
     *
     * Made by ResourceManager::GetGroup and lives as long as its manager, so a reference to it stays valid; ReleaseGroup empties it.
     * The group holds what it loaded, so the cache keeps all of it until the release.
     */
    class AssetGroup {
    public:
        AssetGroup(ResourceManager& manager, PoolString name) : _manager(manager), _name(name) {}

        AssetGroup(const AssetGroup&) = delete;
        AssetGroup& operator=(const AssetGroup&) = delete;

        /// Asks for @p path in the background, the loader picked by its suffix; a path the group already has is left as it is, failed or not
        void Add(StringView path);

        void Add(Span<const PoolString> paths);

        [[nodiscard]] PoolString GetName() const {
            return _name;
        }

        [[nodiscard]] size_t GetTotalCount() const {
            return _items.size();
        }

        [[nodiscard]] size_t GetLoadedCount() const {
            return Count(ResourceState::Loaded);
        }

        [[nodiscard]] size_t GetFailedCount() const {
            return Count(ResourceState::Failed);
        }

        /// The share of the items that are loaded or failed, from 0 to 1; 1 for an empty group
        [[nodiscard]] float GetProgress() const;

        /// Nothing is on the way: a failed item counts as done
        [[nodiscard]] bool IsDone() const {
            return Count(ResourceState::Loading) == 0;
        }

        /// Calls @p visit for every loaded item, in no order; @p visit must not add to the group or release it
        void ForEachLoaded(FunctionRef<void(PoolString path, const IResource& resource)> visit) const;

        /// The sum of GetMemoryUsage() over the loaded items; an item two groups share counts in both
        [[nodiscard]] uint64_t GetMemoryUsage() const;

    private:
        friend class ResourceManager;

        /// Empties the group into @p released, which keeps the references until the GPU is idle
        void Release(Vector<IntrusivePtr<ResourceRequest>>& released);

        [[nodiscard]] size_t Count(ResourceState state) const;

        ResourceManager& _manager;
        PoolString _name;
        UnorderedPoolMap<IntrusivePtr<ResourceRequest>> _items;
    };

}  // namespace BECore
