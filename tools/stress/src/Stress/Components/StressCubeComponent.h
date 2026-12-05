#pragma once

#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Renderer/Render3D/Renderer3D.h>
#include <BECore/Renderer/Render3D/Scene3D.h>
#include <BECore/Scene/IComponent.h>
#include <cstdint>

namespace BECore {
    class IRenderer;
}

namespace BECore::Stress {

    /**
     * @brief The scene `StressCube`: one lit textured cube that turns with the game clock above a floor that shows its shadow, drawn in 3D into
     * the whole output.
     *
     * The 3D passes are recorded in OnDraw() and the lit one loads the colour, so the node stands before the 2D nodes that are to cover the
     * picture. The texture (a checker made in code) and the mesh, which the cube and the floor share, are made at the first draw, for the renderer
     * that draws: another renderer gets its own. A renderer that cannot draw 3D is named in one error and draws neither. The object count does
     * not change the scene. Does nothing while the game is not the active `StressGame`.
     */
    class StressCubeComponent : public IComponent {
        BE_CLASS(StressCubeComponent, CATEGORY = render)
    public:
        StressCubeComponent() = default;
        ~StressCubeComponent() override;

        void OnAttached() override;
        void OnDraw() override;

    private:
        void OnApplicationCleanUp();

        /// Makes the cube on @p renderer; false (logged) when it cannot draw it
        bool Prepare(IRenderer& renderer);
        /// Waits for the GPU and lets go of everything made on a renderer
        void Release();

        Renderer3D _renderer3D;
        Scene3D _scene;  // no instance while there is no cube to draw
        IntrusivePtr<Mesh> _mesh;
        uint64_t _rendererId = 0;  // the renderer Prepare() was last tried on; 0 is never an id
        bool _cleanedUp = false;
    };

}  // namespace BECore::Stress
