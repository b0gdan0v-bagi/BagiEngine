#pragma once

#include <BECore/Types/Types.h>
#include <cstdint>

namespace BECore {

    class WebGlObjects;

    /// The GL names a resource owns, in the members of their kinds; the others are 0
    struct WebGlHandles {
        uint32_t texture = 0;
        uint32_t framebuffer = 0;
        uint32_t buffer = 0;
        uint32_t program = 0;

        /// Deletes what is there and zeroes it. The context the names were made in is current
        void Release();
    };

    /**
     * The handles a resource owns, for as long as it lives: a member of the resource, whose destructor deletes them. When the owner is
     * destroyed first, it deletes them, Get() answers zero handles from then on and the destructor does nothing.
     */
    class WebGlOwnedHandles {
    public:
        WebGlOwnedHandles(WebGlObjects& objects, const WebGlHandles& handles);
        ~WebGlOwnedHandles();

        // The owner keeps the address
        WebGlOwnedHandles(const WebGlOwnedHandles&) = delete;
        WebGlOwnedHandles& operator=(const WebGlOwnedHandles&) = delete;

        [[nodiscard]] const WebGlHandles& Get() const {
            return _handles;
        }
        /// False for a resource of another backend, and of an earlier start of the same one: its names mean nothing to the context of now
        [[nodiscard]] bool IsOwnedBy(const WebGlObjects& objects) const {
            return _objects == &objects;
        }

    private:
        friend class WebGlObjects;

        WebGlObjects* _objects = nullptr;
        WebGlHandles _handles;
    };

    /**
     * The GL objects the resources of one backend own in its context. It keeps no resource alive; it is there so that the context can be
     * destroyed while resources are still held, and a later start finds nothing of the one before. Main thread only.
     */
    class WebGlObjects {
    public:
        WebGlObjects() = default;
        ~WebGlObjects();

        WebGlObjects(const WebGlObjects&) = delete;
        WebGlObjects& operator=(const WebGlObjects&) = delete;

        /// Deletes what the resources still alive own, while the context is current. Safe to repeat
        void Destroy();

    private:
        friend class WebGlOwnedHandles;

        void Release(WebGlOwnedHandles& owner);

        Vector<WebGlOwnedHandles*> _owners;
    };

}  // namespace BECore
