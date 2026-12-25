#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/RefCounted/RefCounted.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Resource/IResource.h>
#include <BECore/Resource/IResourceLoadJob.h>
#include <BECore/Types/Types.h>
#include <TaskSystem/Task.h>

namespace BECore {

    /**
     * @brief Loads one kind of file into an IResource; ResourceManager picks it by the file name's suffix.
     *
     * XmlResourceLoader is the reference implementation.
     */
    class IResourceLoader : public RefCounted {
        BE_CLASS(IResourceLoader, FACTORY_BASE)
    public:
        virtual ~IResourceLoader() = default;

        /** @param extension A suffix of the file name with its dot, e.g. ".xml" or ".ui.xml". */
        virtual bool CanLoad(StringView extension) const = 0;

        /**
         * @brief Must not block the calling thread.
         * @return The loaded resource, or nullptr on failure.
         */
        virtual Task<IntrusivePtr<IResource>> LoadAsync(PoolString path) = 0;

        /** @return The loaded resource, or nullptr on failure. */
        virtual IntrusivePtr<IResource> LoadSync(PoolString path) = 0;

        /// Whether what it loads is a texture of an image file: a pending load of one is reloaded in place like a cached texture
        [[nodiscard]] virtual bool MakesTextures() const {
            return false;
        }

        /// Whether LoadSync is safe on a pool thread, several calls at once (no GPU call, no main-thread service)
        [[nodiscard]] virtual bool LoadsOnAnyThread() const {
            return false;
        }

        /**
         * @brief The background load of @p path (ResourceManager::Request). Main thread, so it may read main-thread services into the job.
         *
         * The default job is safe for any loader: LoadSync in Decode() when LoadsOnAnyThread(), else LoadSync in Finish(), alone in its frame.
         * The job may refer to the loader, which outlives it. nullptr is a failed load.
         */
        [[nodiscard]] virtual UniquePtr<IResourceLoadJob> MakeLoadJob(PoolString path);
    };

}  // namespace BECore
