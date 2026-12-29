#pragma once

#include <BECore/Renderer/Gpu/GpuOwned.h>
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

    /// What a resource owns, in a member of it. Releasing it deletes the names, so the context they were made in is current then
    using WebGlOwnedHandles = GpuOwned<WebGlHandles, WebGlObjects>;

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
        /// context may be a live object of the new one). They stay owned, so a resource made again (GpuOwned::Adopt()) keeps its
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
        friend WebGlOwnedHandles;

        void Adopt(WebGlOwnedHandles& owned);
        void Release(WebGlOwnedHandles& owned);

        GpuOwnedList<WebGlOwnedHandles> _owners;
        Vector<WebGlRenderTarget*> _targets;
    };

}  // namespace BECore
