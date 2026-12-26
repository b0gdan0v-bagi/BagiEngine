#pragma once

#include <BECore/Types/Types.h>
#include <cstdint>

namespace BECore {

    class WebGlObjects;
    class WebGlRenderTarget;

    /// The GL names a resource owns, in the members of their kinds; the others are 0
    struct WebGlHandles {
        uint32_t texture = 0;
        uint32_t framebuffer = 0;
        uint32_t buffer = 0;
        uint32_t program = 0;

        /// Deletes what is there and zeroes it. The context the names were made in is current
        void Release();
        [[nodiscard]] bool IsEmpty() const {
            return texture == 0 && framebuffer == 0 && buffer == 0 && program == 0;
        }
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
        /// The owner, null once it let go
        [[nodiscard]] WebGlObjects* GetOwner() const {
            return _objects;
        }
        /// Names made in the context of now for a resource WebGlObjects::Lose() emptied, which its owner still holds
        void Adopt(const WebGlHandles& handles);
        /// Exchanges the names with @p other of the same owner, both staying where they are. False, nothing changed, otherwise: the names
        /// of one context mean nothing to another
        [[nodiscard]] bool SwapHandles(WebGlOwnedHandles& other) {
            if (!_objects || _objects != other._objects) {
                return false;
            }
            std::swap(_handles, other._handles);
            return true;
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
        /// The context went away with every name in it: zeroes the handles of the live resources without a GL call (a name of the old
        /// context may be a live object of the new one). They stay owned, so a resource made again (WebGlOwnedHandles::Adopt()) keeps its
        /// holders; DisownEmpty() lets go of the rest
        void Lose();
        /// Lets go of the live resources that hold no name, as Destroy() does: from then on they are refused and draw nothing
        void DisownEmpty();

        /// The render targets alive, which a lost context makes again at their size
        [[nodiscard]] const Vector<WebGlRenderTarget*>& GetTargets() const {
            return _targets;
        }
        void AddTarget(WebGlRenderTarget& target);
        void RemoveTarget(WebGlRenderTarget& target);

    private:
        friend class WebGlOwnedHandles;

        void Release(WebGlOwnedHandles& owner);

        Vector<WebGlOwnedHandles*> _owners;
        Vector<WebGlRenderTarget*> _targets;
    };

}  // namespace BECore
