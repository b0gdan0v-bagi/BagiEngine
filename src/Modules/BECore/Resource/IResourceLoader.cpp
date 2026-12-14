#include <BECore/Resource/IResourceLoader.h>
#include <Generated/IResourceLoader.gen.hpp>

namespace BECore {

    namespace {

        /// The job of a loader without one of its own
        class LoadSyncJob final : public IResourceLoadJob {
        public:
            LoadSyncJob(IResourceLoader& loader, PoolString path) : _loader(loader), _path(path), _anyThread(loader.LoadsOnAnyThread()) {}

            void Decode() override {
                if (_anyThread) {
                    _resource = _loader.LoadSync(_path);
                }
            }

            size_t UploadBytes() const override {
                return _anyThread ? 0 : kWholeFrame;
            }

            IntrusivePtr<IResource> Finish() override {
                return _anyThread ? std::move(_resource) : _loader.LoadSync(_path);
            }

        private:
            IResourceLoader& _loader;
            PoolString _path;
            bool _anyThread;
            IntrusivePtr<IResource> _resource;
        };

    }  // namespace

    UniquePtr<IResourceLoadJob> IResourceLoader::MakeLoadJob(PoolString path) {
        return MakeUnique<LoadSyncJob>(*this, path);
    }

}  // namespace BECore
