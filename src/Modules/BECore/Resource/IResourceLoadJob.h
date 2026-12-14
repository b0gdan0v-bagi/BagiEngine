#pragma once

#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Resource/IResource.h>
#include <cstddef>
#include <limits>

namespace BECore {

    /**
     * @brief One background load of a path, made by IResourceLoader::MakeLoadJob on the main thread.
     *
     * Decode() runs once on a pool thread, then Finish() at most once on the main thread in a later frame. A job may be destroyed on
     * either thread without one of them (an evicted or already cached path, shutdown), so its destructor frees CPU data only.
     */
    class IResourceLoadJob {
    public:
        /// The UploadBytes() of a job whose Finish() costs an unknown amount: no other upload shares its frame
        static constexpr size_t kWholeFrame = std::numeric_limits<size_t>::max();

        IResourceLoadJob() = default;
        IResourceLoadJob(const IResourceLoadJob&) = delete;
        IResourceLoadJob& operator=(const IResourceLoadJob&) = delete;
        virtual ~IResourceLoadJob() = default;

        /// Any thread: reads and decodes. No GPU call and no main-thread service
        virtual void Decode() = 0;

        /// Bytes Finish() hands to the GPU, counted against the frame's upload budget; asked after Decode()
        [[nodiscard]] virtual size_t UploadBytes() const = 0;

        /// Main thread: makes the resource; nullptr is a failed load
        [[nodiscard]] virtual IntrusivePtr<IResource> Finish() = 0;
    };

}  // namespace BECore
