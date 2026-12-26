#include "ResourceLoadQueue.h"

#include <BECore/File/Path.h>
#include <BECore/Memory/MemTag.h>
#include <BECore/Profiler/ProfilerClock.h>
#include <BECore/Resource/IResourceLoader.h>
#include <TaskSystem/Awaitables.h>
#include <TaskSystem/TaskManager.h>

namespace BECore {

    ResourceLoadQueue::ResourceLoadQueue(ResourceCache& cache, LoadStats& stats) : _cache(cache), _stats(stats), _mailbox(New<Mailbox>()) {}

    IntrusivePtr<ResourceRequest> ResourceLoadQueue::Add(PoolString path, IResourceLoader* loader, LoadInterest interest) {
        BE_MEM_TAG(Resource);
        if (IntrusivePtr<IResource> cached = _cache.Get(path)) {
            IntrusivePtr<ResourceRequest> request = New<ResourceRequest>(path);
            Note(*request, interest);
            Deliver(*request, std::move(cached));
            return request;
        }
        if (const auto it = _pending.Find(path); it != _pending.end()) {
            Note(*it->second, interest);
            return it->second;
        }

        IntrusivePtr<ResourceRequest> request = New<ResourceRequest>(path);
        Note(*request, interest);
        if (!loader) {
            request->_state = ResourceState::Failed;
            LOG_ERROR("No loader found for: {}", path.ToStringView());
            _stats.Record(path, 0.0, 0.0, nullptr);
            return request;
        }
        request->_loader = loader;
        _pending[path] = request;
        _queued.push_back(request);
        Dispatch();
        return request;
    }

    void ResourceLoadQueue::Update(size_t uploadBudget) {
        {
            LockGuard lock(_mailbox->mutex);
            while (!_mailbox->decoded.empty()) {
                _ready.push_back(std::move(_mailbox->decoded.front()));
                _mailbox->decoded.pop_front();
            }
        }

        size_t spent = 0;
        while (!_ready.empty()) {
            const Decoded& next = _ready.front();
            const bool wanted = next.request->IsWanted();
            // A blocking Load may have cached the path meanwhile: its object is the one, and nothing is uploaded
            IntrusivePtr<IResource> cached = wanted && next.request->_cacheResult ? _cache.Get(next.request->GetPath()) : IntrusivePtr<IResource>();
            if (wanted && !cached && next.request->_stale) {
                _queued.push_back(std::move(_ready.front().request));
                _ready.pop_front();
                --_inFlight;
                continue;
            }
            const size_t bytes = !wanted || cached ? 0 : next.job->UploadBytes();
            const size_t left = spent < uploadBudget ? uploadBudget - spent : 0;
            if (spent > 0 && bytes > left) {
                break;
            }
            spent = bytes > IResourceLoadJob::kWholeFrame - spent ? IResourceLoadJob::kWholeFrame : spent + bytes;

            // Taken out before Finish, which runs loader code that may request again
            Decoded load = std::move(_ready.front());
            _ready.pop_front();
            if (wanted) {
                Finish(std::move(load), std::move(cached));
            } else {
                Forget(*load.request);
            }
            --_inFlight;
        }
        Dispatch();
    }

    void ResourceLoadQueue::DropUnwanted() {
        // A turn of the whole queue keeps the order of what stays
        for (size_t left = _queued.size(); left > 0; --left) {
            IntrusivePtr<ResourceRequest> request = std::move(_queued.front());
            _queued.pop_front();
            if (request->IsWanted()) {
                _queued.push_back(std::move(request));
            } else {
                Forget(*request);
            }
        }
    }

    void ResourceLoadQueue::Note(ResourceRequest& request, LoadInterest interest) {
        if (interest == LoadInterest::Group) {
            ++request._groups;
        } else {
            request._direct = true;
        }
    }

    void ResourceLoadQueue::Forget(const ResourceRequest& request) {
        if (const auto it = _pending.find(request.GetPath()); it != _pending.end() && it->second.Get() == &request) {
            _pending.erase(it);
        }
    }

    void ResourceLoadQueue::Reread(PoolString path) {
        if (const auto it = _pending.find(path); it != _pending.end()) {
            it->second->_stale = true;
        }
    }

    void ResourceLoadQueue::RereadBelow(StringView folder) {
        for (const auto& [path, request] : _pending) {
            if (PathIsUnder(path.ToStringView(), folder)) {
                request->_stale = true;
            }
        }
    }

    bool ResourceLoadQueue::IsTexturePending(PoolString path) const {
        const auto it = _pending.find(path);
        return it != _pending.end() && it->second->_loader->MakesTextures();
    }

    void ResourceLoadQueue::Detach(PoolString path) {
        if (const auto it = _pending.find(path); it != _pending.end()) {
            it->second->_cacheResult = false;
            _pending.erase(it);
        }
    }

    void ResourceLoadQueue::DetachAll() {
        for (const auto& [path, request] : _pending) {
            request->_cacheResult = false;
        }
        _pending.clear();
    }

    size_t ResourceLoadQueue::GetDecodedCount() const {
        LockGuard lock(_mailbox->mutex);
        return _mailbox->decoded.size() + _ready.size();
    }

    Task<void> ResourceLoadQueue::DecodeInBackground(IntrusivePtr<Mailbox> mailbox, IntrusivePtr<ResourceRequest> request, UniquePtr<IResourceLoadJob> job) {
        // A single-thread build runs a task's first slice inside Run(): yielding puts each decode under the frame budget
        co_await Yield();
        const uint64_t start = ProfilerClock::Now();
        {
            BE_MEM_TAG(Resource);
            job->Decode();
        }
        const double decodeMs = LoadStats::MsSince(start);
        LockGuard lock(mailbox->mutex);
        mailbox->decoded.push_back({std::move(request), std::move(job), decodeMs});
    }

    void ResourceLoadQueue::Dispatch() {
        while (_inFlight < kMaxInFlight && !_queued.empty()) {
            IntrusivePtr<ResourceRequest> request = std::move(_queued.front());
            _queued.pop_front();

            if (request->_cacheResult) {
                if (IntrusivePtr<IResource> cached = _cache.Get(request->GetPath())) {
                    Deliver(*request, std::move(cached));
                    continue;
                }
            }
            request->_stale = false;
            UniquePtr<IResourceLoadJob> job = request->_loader->MakeLoadJob(request->GetPath());
            if (!job) {
                _stats.Record(request->GetPath(), 0.0, 0.0, nullptr);
                Deliver(*request, {});
                continue;
            }
            ++_inFlight;
            TaskManager::GetInstance().Run(DecodeInBackground(_mailbox, std::move(request), std::move(job)), TaskPriority::Normal, ThreadType::Background, BE_TASK_LABEL("Decode resource"));
        }
    }

    void ResourceLoadQueue::Finish(Decoded load, IntrusivePtr<IResource> cached) {
        IntrusivePtr<IResource> resource = std::move(cached);
        if (!resource) {
            BE_MEM_TAG(Resource);
            const uint64_t start = ProfilerClock::Now();
            resource = load.job->Finish();
            _stats.Record(load.request->GetPath(), load.decodeMs, LoadStats::MsSince(start), resource.Get());
            if (resource && load.request->_cacheResult) {
                resource = _cache.GetOrPut<IResource>(load.request->GetPath(), std::move(resource));
            }
        }
        Deliver(*load.request, std::move(resource));
    }

    void ResourceLoadQueue::Deliver(ResourceRequest& request, IntrusivePtr<IResource> resource) {
        const bool wasPending = request._loader != nullptr;
        Forget(request);
        if (resource && resource->GetState() != ResourceState::Failed) {
            request._resource = std::move(resource);
            request._state = ResourceState::Loaded;
            return;
        }
        request._state = ResourceState::Failed;
        // A failure that was cached was said when it happened
        if (wasPending) {
            LOG_ERROR("Failed to load resource: {}", request.GetPath().ToStringView());
        }
    }

}  // namespace BECore
