#include <BECore/Application/ApplicationConfig.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Memory/MemTag.h>
#include <BECore/Reflection/AbstractFactory.h>
#include <BECore/Resource/IResourceLoader.h>
#include <BECore/Resource/ResourceManager.h>
#include <BECore/Time/FrameDemand.h>
#include <TaskSystem/TaskManager.h>

namespace BECore {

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

        _settings = LoadApplicationConfig().config._assets;
        LOG_INFO("ResourceManager initialized with {} loaders", _loaders.size());
    }

    void ResourceManager::Update() {
        if (_loads.GetPendingCount() == 0) {
            return;
        }
        BE_PROFILE_SCOPE("ResourceManager::Update");
        _loads.Update(size_t{_settings._uploadKBPerFrame} * 1024);
        // With frames on demand, what is still on the way needs the next frame to arrive
        if (_loads.GetPendingCount() > 0) {
            CoreManager::GetFrameDemand().Request();
        }
    }

    IntrusivePtr<ResourceRequest> ResourceManager::RequestResource(PoolString path) {
        ASSERT(TaskManager::GetInstance().IsMainThread(), "ResourceManager::Request is main-thread only");
        IntrusivePtr<ResourceRequest> request = _loads.Add(path, FindLoaderForPath(path.ToStringView()));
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
