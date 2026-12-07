#pragma once

#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Scene/IComponent.h>
#include <Stress/StressStage3D.h>

namespace BECore::Stress {

    /**
     * @brief The scene `StressCube`: one lit textured cube that turns with the game clock above a floor that shows its shadow, drawn in 3D into
     * the whole output.
     *
     * The 3D passes are recorded in OnDraw() and the lit one loads the colour, so the node stands before the 2D nodes that are to cover the
     * picture. The cube and the floor share the mesh of the StressStage3D. A renderer that cannot draw 3D draws neither. The object count does
     * not change the scene. Does nothing while the game is not the active `StressGame`.
     */
    class StressCubeComponent : public IComponent {
        BE_CLASS(StressCubeComponent, CATEGORY = render)
    public:
        StressCubeComponent() = default;
        ~StressCubeComponent() override = default;

        void OnAttached() override;
        void OnDraw() override;

    private:
        /// Puts the camera, the light, the cube and the floor into the empty scene
        void Build();

        StressStage3D _stage{"StressCubeComponent"};
    };

}  // namespace BECore::Stress
