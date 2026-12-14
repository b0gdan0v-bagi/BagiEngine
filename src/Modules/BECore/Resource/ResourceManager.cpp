#include <BECore/Application/ApplicationConfig.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Memory/MemTag.h>
#include <BECore/Reflection/AbstractFactory.h>
#include <BECore/Renderer/IRenderer.h>
#include <BECore/Resource/IResourceLoader.h>
#include <BECore/Resource/ResourceManager.h>
#include <BECore/Time/FrameDemand.h>
#include <TaskSystem/TaskManager.h>

namespace BECore {

    namespace {

        constexpr uint64_t kBytesPerMB = 1024 * 1024;

        /// A frame in flight may still draw from a texture that is about to lose its last holder
        void WaitForGpu() {
            if (const auto& renderer = CoreManager::GetRenderer()) {
                renderer->WaitIdle();
            }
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
        if (_loads.GetPendingCount() == 0 && _released.empty() && !IsTrimDue()) {
            return;
        }
        BE_PROFILE_SCOPE("ResourceManager::Update");
        FreeReleased();
        _loads.Update(size_t{_settings._uploadKBPerFrame} * 1024);
        TrimToBudget();  // after the deliveries, so what arrived in this frame is weighed with the rest
        // With frames on demand, what is still on the way needs the next frame to arrive
        if (_loads.GetPendingCount() > 0) {
            CoreManager::GetFrameDemand().Request();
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
        if (_released.empty()) {
            return;
        }
        WaitForGpu();
        for (IntrusivePtr<ResourceRequest>& request : _released) {
            const PoolString path = request->GetPath();
            request.Reset();
            _cache.RemoveIfUnused(path);
        }
        _released.clear();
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

        const uint64_t budget = _settings._budgetMB * kBytesPerMB;
        Vector<IntrusivePtr<IResource>> evicted;
        const uint64_t left = _cache.TakeLeastRecentlyUsed(budget, evicted);
        if (!evicted.empty()) {
            WaitForGpu();
            evicted.clear();
        }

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
        _cache.Clear();
    }

    size_t ResourceManager::TrimCache() {
        return _cache.RemoveUnused();
    }

    bool ResourceManager::Evict(StringView path) {
        const PoolString key = PoolString::Intern(path);
        _loads.Detach(key);
        return _cache.Remove(key);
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
        const size_t nameStart = path.find_last_of("/\\");
        const StringView name = nameStart == StringView::npos ? path : path.substr(nameStart + 1);
        for (size_t dot = name.find('.'); dot != StringView::npos; dot = name.find('.', dot + 1)) {
            if (auto* loader = FindLoader(name.substr(dot))) {
                return loader;
            }
        }
        return nullptr;
    }

}  // namespace BECore
