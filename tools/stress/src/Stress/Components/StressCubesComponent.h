#pragma once

#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Renderer/Render3D/RenderQuality.h>
#include <BECore/Scene/IComponent.h>
#include <BECore/Types/Types.h>
#include <Stress/CubeField.h>
#include <Stress/StressStage3D.h>
#include <cstddef>
#include <cstdint>

namespace BECore::SceneEvents {
    struct SceneUpdateEvent;
}

namespace BECore::Stress {

    struct StressSettings;

    /**
     * @brief The scene `StressCubes`: `StressState::GetCount()` lit cubes (`CubeField`) that turn with the game clock above a floor, all
     * instances of the mesh of the StressStage3D, with a shadow map unless `--stress-no-shadow`. `--stress-world` widens field and floor under the
     * same camera and light, so part of the field is outside what they see; `--stress-no-culling` draws those too. `--stress-decals` lays decals on
     * the floor.
     *
     * The scene is built again only when `StressState::Version()` or the running quality level moved. The model matrices are written in the
     * scene update and the 3D passes recorded in OnDraw(), so a measured run tells the two apart (`updateMs`, `drawMs`). A renderer that cannot
     * draw 3D draws nothing. Does nothing without a stress context (`FindStressContext`).
     */
    class StressCubesComponent : public IComponent {
        BE_CLASS(StressCubesComponent, CATEGORY = render)
    public:
        StressCubesComponent() = default;
        ~StressCubesComponent() override = default;

        void OnAttached() override;
        void OnDraw() override;

    private:
        void OnUpdate(const SceneEvents::SceneUpdateEvent& event);

        /// The renderer to draw on, with the scene filled for the count of the state; null while there is nothing to draw
        IRenderer* Refresh();
        /// Puts the camera, the light, @p count cubes and the floor into the scene, the cubes where the clock has them, limited to the running
        /// quality level
        void Build(uint32_t count, const StressSettings& settings);
        /// Writes the model matrices of the cubes @p seconds of game time after the start
        void Turn(double seconds);

        StressStage3D _stage{"StressCubesComponent"};
        Vector<CubePlacement> _cubes;                   // one per instance of the scene before the floor
        uint64_t _builtVersion = 0;                     // the StressState version the scene was last brought to; 0 is never a version
        QualityLevel _builtLevel = QualityLevel::High;  // the quality level whose limits the scene holds, once built
    };

}  // namespace BECore::Stress
