#pragma once

#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Renderer/ITexture.h>
#include <BECore/Renderer/Render3D/Renderer3D.h>
#include <BECore/Renderer/Render3D/Scene3D.h>
#include <BECore/Types/Types.h>
#include <Events/SubscriptionHolder.h>
#include <Stress/StressSettings.h>
#include <cstdint>

namespace BECore {
    class IRenderer;
}

namespace BECore::Stress {

    /**
     * @brief What a 3D scene of the stress app holds on a renderer: the 3D renderer, the Scene3D, the unit cube mesh, the checker texture and, for
     * `--stress-post=lut`, the colour table.
     *
     * All of it belongs to the renderer it was made for. It goes, after WaitIdle(), for another renderer, with this object and on the
     * application's clean-up (ReleaseAtCleanUp()), the instances of the scene with it: an owner that finds GetScene() without instances fills
     * it again, camera and light included. A renderer that cannot draw 3D is named in one line (LogNoGpuDevice()).
     */
    class StressStage3D : public SubscriptionHolder {
    public:
        /// @p owner is who the errors name; it outlives this object
        explicit StressStage3D(StringView owner) : _owner(owner) {}
        ~StressStage3D() override;

        /// For the owner's OnAttached(): a listener subscribed after the renderer's own runs before the renderer destroys its device
        void ReleaseAtCleanUp();

        /// The renderer to draw on, with the mesh and the checker made for it; null while there is nothing to draw with
        IRenderer* Prepare();

        /// Renderer3D::SetCullingEnabled() of the renderer of this stage
        void SetCullingEnabled(bool enabled) {
            _renderer3D.SetCullingEnabled(enabled);
        }

        /// Sets `Scene3D::post` to the steps of @p post, making the colour table on the renderer when it asks for one (once per renderer); a table
        /// the renderer does not make is logged and the grade is left out
        void ApplyPost(const StressPost& post);

        /// Draws the scene into the whole output over what is there; a failure is logged and not tried again on this renderer
        void Render(IRenderer& renderer, PoolString passName);

        Scene3D& GetScene() {
            return _scene;
        }
        /// The mesh and the texture are there while Prepare() gives a renderer
        Mesh* GetMesh() const {
            return _mesh.Get();
        }
        const IntrusivePtr<ITexture>& GetChecker() const {
            return _checker;
        }

    private:
        void OnApplicationCleanUp();
        void Make(IRenderer& renderer);
        /// Waits for the GPU and lets go of everything made on a renderer
        void Release();

        StringView _owner;
        Renderer3D _renderer3D;
        Scene3D _scene;
        IntrusivePtr<Mesh> _mesh;
        IntrusivePtr<ITexture> _checker;
        IntrusivePtr<ITexture> _lut;
        uint64_t _rendererId = 0;  // the renderer Make() was last tried on; 0 is never an id
        bool _cleanedUp = false;
    };

}  // namespace BECore::Stress
