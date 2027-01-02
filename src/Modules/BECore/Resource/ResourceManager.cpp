#include <BECore/Application/ApplicationConfig.h>
#include <BECore/File/Path.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Memory/MemTag.h>
#include <BECore/Profiler/FrameStats/FrameStatsCollector.h>
#include <BECore/Reflection/AbstractFactory.h>
#include <BECore/Renderer/IRenderer.h>
#include <BECore/Renderer/ITexture.h>
#include <BECore/Resource/DataTexturePath.h>
#include <BECore/Resource/IResourceLoader.h>
#include <BECore/Resource/ResourceManager.h>
#include <BECore/Time/FrameDemand.h>
#include <TaskSystem/TaskManager.h>

namespace BECore {

    namespace {

        constexpr uint64_t kBytesPerMB = 1024 * 1024;

        /// The frame counters of the loads that are on the way
        struct CounterNames {
            static constexpr auto pending = "Pending loads"_intern;
            static constexpr auto cacheMB = "Asset cache MB"_intern;
        };

        /// A frame in flight may still draw from a texture that is about to lose its last holder
        void WaitForGpu() {
            if (const auto& renderer = CoreManager::GetRenderer()) {
                renderer->WaitIdle();
            }
        }

        /// The key of the data texture of @p file, when anything could have made one: a key nobody interned names nothing, and asking
        /// does not add it to the pool
        Optional<PoolString> FindDataKey(StringView file) {
            if (file.empty() || IsDataTexturePath(file)) {
                return std::nullopt;
            }
            return PoolString::Find(StringView(DataTexturePath(file)));
        }

    }  // namespace

    void ResourceManager::Initialize() {
        BE_PROFILE_SCOPE("ResourceManager::Initialize");
        BE_MEM_TAG(Resource);
        LOG_INFO("Initializing ResourceManager...");

        // A loader registers itself in the factory when its .gen.hpp is included in its own .cpp.
        for (const auto& meta : AbstractFactory<IResourceLoader>::GetInstance().GetRegisteredTypes()) {
            auto loader = AbstractFactory<IResourceLoader>::GetInstance().Create(meta);
            if (loader) {
                RegisterLoader(std::move(loader));
            }
        }

        SetSettings(LoadApplicationConfig().config._assets);
        LOG_INFO("ResourceManager initialized with {} loaders", _loaders.size());
    }

    void ResourceManager::Update() {
        if (_loads.GetPendingCount() == 0 && _released.empty() && _retired.empty() && !IsTrimDue()) {
            return;
        }
        BE_PROFILE_SCOPE("ResourceManager::Update");
        const bool loading = _loads.GetPendingCount() > 0;
        FreeReleased();
        _loads.Update(size_t{_settings._uploadKBPerFrame} * 1024);
        TrimToBudget();  // after the deliveries, so what arrived in this frame is weighed with the rest
        if (loading) {
            SetFrameCounters();  // also in the frame of the last delivery, so a graph ends at nothing pending
        }
        // With frames on demand, what is still on the way needs the next frame to arrive
        if (_loads.GetPendingCount() > 0) {
            CoreManager::GetFrameDemand().Request();
        }
    }

    void ResourceManager::SetFrameCounters() const {
        FrameStatsCollector& stats = CoreManager::GetFrameStats();
        stats.SetCounter(CounterNames::pending, static_cast<double>(_loads.GetPendingCount()));
        stats.SetCounter(CounterNames::cacheMB, static_cast<double>(_cache.GetTotalMemoryUsage()) / static_cast<double>(kBytesPerMB));
    }

    void ResourceManager::RecordLoad(PoolString path, uint64_t startTicks, const IResource* resource) {
        const double ms = LoadStats::MsSince(startTicks);
        const bool heldMain = TaskManager::GetInstance().IsMainThread();
        _stats.Record(path, heldMain ? 0.0 : ms, heldMain ? ms : 0.0, resource);
    }

    IResourceLoader* ResourceManager::FindLoaderOrReport(PoolString path) {
        IResourceLoader* const loader = FindLoaderForPath(path.ToStringView());
        if (!loader) {
            LOG_ERROR("No loader found for: {}", path.ToStringView());
            _stats.Record(path, 0.0, 0.0, nullptr);
        }
        return loader;
    }

    bool ResourceManager::RecordLoadResult(PoolString path, uint64_t startTicks, const IResource* resource) {
        RecordLoad(path, startTicks, resource);
        if (!resource) {
            LOG_ERROR("Failed to load resource: {}", path.ToStringView());
        }
        return resource != nullptr;
    }

    uint64_t ResourceManager::GetBudgetBytes() const {
        return _settings._budgetMB * kBytesPerMB;
    }

    void ResourceManager::ForEachGroup(FunctionRef<void(const AssetGroup&)> visit) const {
        for (const auto& [name, group] : _groups) {
            if (group->GetTotalCount() > 0) {
                visit(*group);
            }
        }
    }

    AssetGroup& ResourceManager::GetGroup(PoolString name) {
        BE_MEM_TAG(Resource);
        UniquePtr<AssetGroup>& group = _groups[name];
        if (!group) {
            group = MakeUnique<AssetGroup>(*this, name);
        }
        return *group;
    }

    void ResourceManager::ReleaseGroup(PoolString name) {
        ASSERT(TaskManager::GetInstance().IsMainThread(), "ResourceManager::ReleaseGroup is main-thread only");
        const auto it = _groups.find(name);
        if (it == _groups.end()) {
            return;
        }
        it->second->Release(_released);
        _loads.DropUnwanted();
        if (!_released.empty()) {
            CoreManager::GetFrameDemand().Request();
        }
    }

    void ResourceManager::FreeReleased() {
        if (_released.empty() && _retired.empty()) {
            return;
        }
        WaitForGpu();
        _retired.clear();
        if (_released.empty()) {
            return;
        }
        Vector<PoolString> paths;
        paths.reserve(_released.size());
        for (const IntrusivePtr<ResourceRequest>& request : _released) {
            paths.push_back(request->GetPath());
        }
        _released.clear();
        // What one of them holds (a material its textures) is free only once that one is gone, in whatever order they were released
        for (bool removed = true; removed;) {
            removed = false;
            for (const PoolString path : paths) {
                removed = _cache.RemoveIfUnused(path) || removed;
            }
        }
        _trimWanted = true;
    }

    bool ResourceManager::IsTrimDue() const {
        return _settings._budgetMB != 0 && (_trimWanted || _cache.GetStoreCount() != _trimmedStores);
    }

    void ResourceManager::TrimToBudget() {
        if (!IsTrimDue()) {
            return;
        }
        BE_PROFILE_SCOPE("ResourceManager::TrimToBudget");
        _trimWanted = false;
        _trimmedStores = _cache.GetStoreCount();  // read first: a store during the walk is weighed by the next one

        const uint64_t budget = GetBudgetBytes();
        Vector<IntrusivePtr<IResource>> evicted;
        uint64_t left = 0;
        // Again while over the budget: what only a dropped resource held (a material its textures) is unused once that one is destroyed
        do {
            left = _cache.TakeLeastRecentlyUsed(budget, evicted);
            if (evicted.empty()) {
                break;
            }
            WaitForGpu();
            evicted.clear();
        } while (left > budget);

        if (left <= budget) {
            _overBudgetReported = false;
        } else if (!_overBudgetReported) {
            _overBudgetReported = true;
            LOG_WARNING("ResourceManager: the resources in use take {} MB, over the budget of {} MB", left / kBytesPerMB, _settings._budgetMB);
        }
    }

    IntrusivePtr<ResourceRequest> ResourceManager::RequestResource(PoolString path, LoadInterest interest) {
        ASSERT(TaskManager::GetInstance().IsMainThread(), "ResourceManager::Request is main-thread only");
        IntrusivePtr<ResourceRequest> request = _loads.Add(path, FindLoaderForPath(path.ToStringView()), interest);
        if (request->GetState() == ResourceState::Loading) {
            CoreManager::GetFrameDemand().Request();
        }
        return request;
    }

    void ResourceManager::RegisterLoader(IntrusivePtr<IResourceLoader> loader) {
        if (!loader) {
            LOG_ERROR("Attempted to register null loader");
            return;
        }

        _loaders.push_back(std::move(loader));
    }

    void ResourceManager::ClearCache() {
        LOG_INFO("Clearing resource cache ({} resources)", _cache.GetCount());
        _loads.DetachAll();
        if (_cache.HasUnused() || !_retired.empty()) {
            WaitForGpu();
        }
        _retired.clear();
        _cache.Clear();
    }

    size_t ResourceManager::TrimCache() {
        if (_cache.HasUnused()) {
            WaitForGpu();
        }
        size_t removed = 0;
        // One pass misses what a dropped resource held when it came earlier in the walk
        while (const size_t pass = _cache.RemoveUnused()) {
            removed += pass;
        }
        return removed;
    }

    bool ResourceManager::Evict(StringView path) {
        bool evicted = EvictKey(PoolString::Intern(path));
        if (const Optional<PoolString> data = FindDataKey(path)) {
            evicted = EvictKey(*data) || evicted;
        }
        return evicted;
    }

    bool ResourceManager::EvictKey(PoolString key) {
        _loads.Detach(key);
        if (_cache.IsUnused(key)) {
            WaitForGpu();
        }
        return _cache.Remove(key);
    }

    void ResourceManager::Replace(PoolString path, IntrusivePtr<IResource> resource) {
        ASSERT(TaskManager::GetInstance().IsMainThread(), "ResourceManager::Replace is main-thread only");
        _loads.Detach(path);
        if (_cache.IsUnused(path)) {
            WaitForGpu();
        }
        _cache.Put(path, std::move(resource));
    }

    bool ResourceManager::IsTexturePending(PoolString path) const {
        if (_loads.IsTexturePending(path)) {
            return true;
        }
        const Optional<PoolString> data = FindDataKey(path.ToStringView());
        return data && _loads.IsTexturePending(*data);
    }

    std::expected<bool, String> ResourceManager::ReloadTexture(PoolString path) {
        ASSERT(TaskManager::GetInstance().IsMainThread(), "ResourceManager::ReloadTexture is main-thread only");
        std::expected<bool, String> colour = ReloadTextureKey(path);
        const Optional<PoolString> dataKey = FindDataKey(path.ToStringView());
        if (!dataKey) {
            return colour;
        }
        // Also after a failure of the colour one: a pending data load has to hear of the change
        std::expected<bool, String> data = ReloadTextureKey(*dataKey);
        if (!colour || !data) {
            return !colour ? colour : data;
        }
        return *colour || *data;
    }

    std::expected<bool, String> ResourceManager::ReloadTextureKey(PoolString path) {
        BE_MEM_TAG(Resource);
        const IntrusivePtr<IResource> cached = _cache.Get(path);
        if (!cached) {
            _loads.Reread(path);
        }
        auto* texture = dynamic_cast<ITexture*>(cached.Get());
        if (!texture) {
            return false;
        }

        IntrusivePtr<IResource> loaded = LoadUncached(path);
        auto* fresh = dynamic_cast<ITexture*>(loaded.Get());
        if (!fresh || !texture->TakeContent(*fresh)) {
            String error = Format("cannot reload the texture '{}', the old picture stays", path.ToStringView());
            LOG_WARNING("ResourceManager: {}", error);
            return std::unexpected(std::move(error));
        }
        _retired.push_back(std::move(loaded));
        _trimWanted = true;  // the new picture may take more than the old one, and no store tells it
        CoreManager::GetFrameDemand().Request();
        return true;
    }

    IntrusivePtr<IResource> ResourceManager::LoadUncached(PoolString path) {
        BE_MEM_TAG(Resource);
        IResourceLoader* const loader = FindLoaderForPath(path.ToStringView());
        if (!loader) {
            return {};
        }
        const uint64_t start = ProfilerClock::Now();
        IntrusivePtr<IResource> loaded = loader->LoadSync(path);
        RecordLoad(path, start, loaded.Get());
        return loaded;
    }

    const ResourceCache& ResourceManager::GetCache() const {
        return _cache;
    }

    IResourceLoader* ResourceManager::FindLoader(StringView extension) const {
        for (const auto& loader : _loaders) {
            if (loader->CanLoad(extension)) {
                return loader.Get();
            }
        }
        return nullptr;
    }

    IResourceLoader* ResourceManager::FindLoaderForPath(StringView path) const {
        const StringView name = PathFilenameAnySeparator(TextureFilePath(path));
        for (size_t dot = name.find('.'); dot != StringView::npos; dot = name.find('.', dot + 1)) {
            if (auto* loader = FindLoader(name.substr(dot))) {
                return loader;
            }
        }
        return nullptr;
    }

}  // namespace BECore
