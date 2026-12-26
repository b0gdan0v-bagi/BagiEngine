#pragma once

#include <BECore/Scene/Components/ParticleEmitterBaseComponent.h>

namespace BECore {

    /**
     * @brief Plays a `ParticleEffect` at its node in the 2D scene: the glue between the effect, the node's box and the renderer (`Particles/CLAUDE.md`).
     *
     * Draws all its live particles as one `DrawGeometry` batch under the effect's blend mode. Emission is centered on the upright rect of the
     * node's box (`NodeBox.h`; scaled, not turned; the shape `Rect` fills it). The particles keep the place they were born at when the node
     * moves later.
     */
    class ParticleEmitterComponent : public ParticleEmitterBaseComponent {
        BE_CLASS(ParticleEmitterComponent, ICON = sparkles, CATEGORY = animation)
    public:
        ParticleEmitterComponent() = default;
        ~ParticleEmitterComponent() override = default;

        void OnDraw() override;
        bool KeepsPlaceOnOriginShift() const override {
            return true;
        }
        void ReportProblems(const SceneNode& node, ComponentProblems& problems) const override;

        /// Spawn @p count particles now around (@p x, @p y) in scene units; -1 is the effect's `burstCount`. @p tint multiplies their color
        BE_FUNCTION void Burst(float x, float y, int32_t count = kEffectBurstCount, Color tint = Color(255, 255, 255, 255));

        /// `Burst` at the center of the node's upright rect: what the `burstAction` does
        BE_FUNCTION void BurstAtCenter(int32_t count = kEffectBurstCount, Color tint = Color(255, 255, 255, 255));

    protected:
        void StepSimulation(float dt) override;
        void ReserveGeometry(int32_t maxParticles) override;
        void BurstByAction() override;

    private:
        [[nodiscard]] Rect NodeRect() const;

        Vector<GeometryVertex> _vertices;  ///< scratch of `OnDraw`, reserved with the pool
        Vector<int> _indices;
    };

}  // namespace BECore
