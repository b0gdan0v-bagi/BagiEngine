#pragma once

#include <BECore/RefCounted/New.h>
#include <BECore/Resource/IResourceLoader.h>
#include <BECore/Threading/LockGuards.h>
#include <BECore/Threading/Mutex.h>
#include <TaskSystem/TaskManager.h>
#include <atomic>
#include <chrono>
#include <thread>

namespace BECore::Tests {

    /// What the probe resources that die write down: one entry each, the value @p clock had then (0 without a clock)
    struct ProbeDeaths {
        const uint32_t* clock = nullptr;
        Vector<uint32_t> at;
    };

    /// A resource with nothing in it, of a chosen state and reported size
    class ProbeResource : public IResource {
    public:
        ProbeResource(PoolString path, ResourceState state, uint64_t bytes = 1, ProbeDeaths* deaths = nullptr) : _path(path), _bytes(bytes), _deaths(deaths), _state(state) {}

        ~ProbeResource() override {
            if (_deaths) {
                _deaths->at.push_back(_deaths->clock ? *_deaths->clock : 0);
            }
        }

        ResourceState GetState() const override {
            return _state;
        }

        PoolString GetPath() const override {
            return _path;
        }

        uint64_t GetMemoryUsage() const override {
            return _bytes;
        }

        PoolString GetTypeName() const override {
            return {};
        }

        IntrusivePtr<IResource> holds;  ///< another resource this one keeps, as a material keeps its textures

    private:
        PoolString _path;
        uint64_t _bytes;
        ProbeDeaths* _deaths;
        ResourceState _state;
    };

    /// `.plainprobe`: a loader with LoadSync alone, so it gets the default job. A path with "null" loads nothing, one with "broken" gives a Failed resource
    class PlainProbeLoader : public IResourceLoader {
    public:
        explicit PlainProbeLoader(bool anyThread = false) : _anyThread(anyThread) {}

        [[nodiscard]] bool CanLoad(StringView extension) const override {
            return extension == ".plainprobe";
        }

        Task<IntrusivePtr<IResource>> LoadAsync(PoolString path) override {
            co_return LoadSync(path);
        }

        IntrusivePtr<IResource> LoadSync(PoolString path) override {
            ++loads;
            if (!TaskManager::GetInstance().IsMainThread()) {
                ++offMainLoads;
            }
            if (path.ToStringView().find("null") != StringView::npos) {
                return {};
            }
            const bool broken = path.ToStringView().find("broken") != StringView::npos;
            return New<ProbeResource>(path, broken ? ResourceState::Failed : ResourceState::Loaded);
        }

        [[nodiscard]] bool LoadsOnAnyThread() const override {
            return _anyThread;
        }

        std::atomic<uint32_t> loads{0};
        std::atomic<uint32_t> offMainLoads{0};

    private:
        bool _anyThread;
    };

    /// `.jobprobe`: a loader with a job of its own, of a chosen upload size, that counts what runs where
    class JobProbeLoader : public IResourceLoader {
    public:
        [[nodiscard]] bool CanLoad(StringView extension) const override {
            return extension == ".jobprobe";
        }

        Task<IntrusivePtr<IResource>> LoadAsync(PoolString path) override {
            co_return LoadSync(path);
        }

        IntrusivePtr<IResource> LoadSync(PoolString path) override {
            std::this_thread::sleep_for(pause);
            return Make(path);
        }

        UniquePtr<IResourceLoadJob> MakeLoadJob(PoolString path) override {
            return MakeUnique<Job>(*this, path);
        }

        /// The paths decoded so far, in the order the pool got to them
        [[nodiscard]] Vector<PoolString> GetDecoded() const {
            LockGuard lock(_mutex);
            return _decoded;
        }

        std::chrono::milliseconds pause{0};  ///< what a Decode() and a LoadSync() take at least
        size_t uploadBytes = 0;
        uint64_t resourceBytes = 1;     ///< what the resources made from now on report
        ProbeDeaths* deaths = nullptr;  ///< where they write their end down; it must outlive them
        std::atomic<uint32_t> offMainDecodes{0};
        uint32_t finishes = 0;

    private:
        class Job final : public IResourceLoadJob {
        public:
            Job(JobProbeLoader& loader, PoolString path) : _loader(loader), _path(path) {}

            void Decode() override {
                if (!TaskManager::GetInstance().IsMainThread()) {
                    ++_loader.offMainDecodes;
                }
                std::this_thread::sleep_for(_loader.pause);
                LockGuard lock(_loader._mutex);
                _loader._decoded.push_back(_path);
            }

            size_t UploadBytes() const override {
                return _loader.uploadBytes;
            }

            IntrusivePtr<IResource> Finish() override {
                ++_loader.finishes;
                return _loader.Make(_path);
            }

        private:
            JobProbeLoader& _loader;
            PoolString _path;
        };

        IntrusivePtr<IResource> Make(PoolString path) const {
            return New<ProbeResource>(path, ResourceState::Loaded, resourceBytes, deaths);
        }

        mutable Mutex _mutex{BE_LOCK_SITE("Job probe")};
        Vector<PoolString> _decoded;
    };

}  // namespace BECore::Tests
