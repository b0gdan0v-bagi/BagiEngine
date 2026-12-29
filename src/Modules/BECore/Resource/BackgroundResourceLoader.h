#pragma once

#include <BECore/Resource/IResourceLoader.h>
#include <TaskSystem/TaskLabel.h>

namespace BECore {

    /**
     * @brief A loader whose whole work runs on any thread: LoadAsync runs Load on the pool, LoadSync on the caller's thread.
     *
     * Load() is called from several threads at once, so it makes no GPU call and asks no main-thread service.
     */
    class BackgroundResourceLoader : public IResourceLoader {
        BE_CLASS(BackgroundResourceLoader)
    public:
        ~BackgroundResourceLoader() override = default;

        Task<IntrusivePtr<IResource>> LoadAsync(PoolString path) override;
        IntrusivePtr<IResource> LoadSync(PoolString path) override;

        bool LoadsOnAnyThread() const override {
            return true;
        }

    protected:
        /// @param label Names the task of LoadAsync in a profiler trace
        explicit BackgroundResourceLoader(TaskLabel label) : _label(label) {}

        /** @return The loaded resource, or nullptr on failure. */
        virtual IntrusivePtr<IResource> Load(PoolString path) = 0;

    private:
        TaskLabel _label;
    };

}  // namespace BECore
