#pragma once

#include <BECore/Renderer/Render3D/Billboard.h>
#include <BECore/Scene/Components/ParticleEmitterBaseComponent.h>
#include <BECore/Scene/Spatial/SpatialRegistration.h>
#include <BECore/Utils/PassKey.h>

namespace BECore {

    class SceneSpatialSystem;

    /**
     * @brief Plays a `ParticleEffect` at its node in the 3D world: billboards that the 3D pass of the scene draws (`Particles/CLAUDE.md`, "In 3D").
     *
     * The node's world matrix places the births and aims the cone along its +Y; a particle stays where it was born. The effect's
     * lengths are world units, and what a file leaves out of them is this component's default, not the effect's.
     */
    class ParticleEmitter3DComponent : public ParticleEmitterBaseComponent {
        BE_CLASS(ParticleEmitter3DComponent, ICON = sparkles, CATEGORY = animation)
    public:
        ParticleEmitter3DComponent();
        ~ParticleEmitter3DComponent() override = default;

        /// The scene's light falls on the particles (`rendering-module.md`, "Billboards"); else each shows the effect's colour
        BE_REFLECT_FIELD bool _lit = false;

        bool HasOnDraw() const override {
            return false;
        }
        bool IsSpatial() const override {
            return true;
        }
        void OnAttached() override;
        void OnDetached() override;
        void OnOriginShift(const OriginShift& shift) override;

        /// Spawn @p count particles now in the emitter's shape; -1 is the effect's `burstCount`. @p tint multiplies their color
        BE_FUNCTION void Burst(int32_t count = kEffectBurstCount, Color tint = Color(255, 255, 255, 255));

        /// The live particles as one group of billboards, built now into the component's own memory: good until the next update or call
        [[nodiscard]] BillboardGroup BuildGroup(PassKey<SceneSpatialSystem>);

    protected:
        void StepSimulation(float dt) override;
        void ReserveGeometry(int32_t maxParticles) override;
        void BurstByAction() override;

    private:
        Vector<Billboard> _billboards;  ///< what `BuildGroup` spans, reserved with the pool
        SpatialRegistration _registration;
    };

}  // namespace BECore
