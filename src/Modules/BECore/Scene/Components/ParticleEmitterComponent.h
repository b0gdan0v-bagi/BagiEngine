#pragma once

#include <BECore/Particles/ParticleEffect.h>
#include <BECore/Particles/ParticleSimulation.h>
#include <BECore/Renderer/ITexture.h>
#include <BECore/Resource/ResourceHandle.h>
#include <BECore/Scene/IComponent.h>

namespace BECore {

    namespace InputEvents {
        struct ActionEvent;
    }  // namespace InputEvents

    namespace SceneEvents {
        struct SceneUpdateEvent;
    }  // namespace SceneEvents

    /**
     * @brief Plays a `ParticleEffect` at its node: the glue between the effect, the scene and the renderer (`Particles/CLAUDE.md`).
     *
     * Updates by game time (the sum of `SceneUpdateEvent::deltaTime`, so a held frame moves nothing) and draws all its live particles
     * as one `DrawGeometry` batch under the effect's blend mode. Emission is centered on the upright rect of the node's box (`NodeBox.h`;
     * scaled, not turned; the shape `Rect` fills it). The particles keep the place they were born at when the node moves later. The effect is read on every update, so an
     * edit in the inspector takes effect at once without a restart. It asks the main loop for frames while it has something to move
     * (`Particles/CLAUDE.md`, "The component").
     */
    class ParticleEmitterComponent : public IComponent {
        BE_CLASS(ParticleEmitterComponent, ICON = sparkles, CATEGORY = animation)
    public:
        ParticleEmitterComponent();
        ~ParticleEmitterComponent() override = default;

        static constexpr int32_t kEffectBurstCount = -1;  ///< the `count` of `Burst` that means the effect's own `burstCount`

        BE_REFLECT_FIELD ParticleEffect _effect;
        BE_REFLECT_FIELD bool _playOnStart = true;  ///< `Play()` when the component is attached; the first update then fires a one-shot effect
        BE_REFLECT_FIELD PoolString _burstAction;   ///< an `InputEvents::ActionEvent` of this name bursts the effect's `burstCount` at the node's center; empty is none

        void OnAttached() override;
        void OnDraw() override;
        void ReportProblems(const SceneNode& node, ComponentProblems& problems) const override;

        /// Restart the schedule (a one-shot effect fires at the next update); the live particles stay and finish
        void Play();

        /// No new particles; the live ones finish
        void Stop();

        /// Stop and remove every live particle
        void Clear();

        /// Spawn @p count particles now around (@p x, @p y) in scene units; -1 is the effect's `burstCount`. @p tint multiplies their color
        void Burst(float x, float y, int32_t count = kEffectBurstCount, Color tint = Color(255, 255, 255, 255));

        /// `Burst` at the center of the node's upright rect: what the `burstAction` does
        void BurstAtCenter(int32_t count = kEffectBurstCount, Color tint = Color(255, 255, 255, 255));

        /**
         * @brief Advance the emitter by @p dt seconds with no scene update (the editor's preview)
         *
         * In the Edit state no scene update runs, so the Particle Editor is the caller. Does the work of an update (a changed sprite is loaded, the
         * pool is reserved, the simulation steps) and nothing the update does for the main loop: it asks for no frame, and a decorative effect is stepped
         * also while the frame loop holds decorative loops. A disabled emitter does nothing, as it is frozen in a scene.
         */
        void AdvancePreview(float dt);

        /**
         * @brief Put the emitter back in the state `OnAttached` leaves: no live particle, and `Play()` when `_playOnStart`, else `Stop()`
         *
         * Not `Clear()`: that one leaves a one-shot consumed, and a Play session that starts on these objects (they go on as the game) must fire it as
         * an untouched scene would. The editor calls it when a preview ends.
         */
        void ResetPreview();

        /**
         * Draw builds the vertices through `TaskManager::ParallelFor` when at least @p minParticles are alive, on the drawing thread below
         * that. 0 never goes parallel. The picture is byte-equal either way; a game's switch and a test hook.
         */
        void SetParallelMinParticles(size_t minParticles);

        [[nodiscard]] bool IsEmitting() const {
            return _simulation.IsEmitting();
        }

        [[nodiscard]] size_t GetLiveCount() const {
            return _simulation.GetLiveCount();
        }

        /// Whether the frame loop has to keep running for this emitter (`ParticleSimulation::NeedsFrames`); never while it is disabled, which freezes it
        [[nodiscard]] bool NeedsFrames() const {
            return IsEnabled() && _simulation.NeedsFrames();
        }

        [[nodiscard]] const ParticleSimulation& GetSimulation() const {
            return _simulation;
        }

        /**
         * @brief Draw the particles with a texture that does not come from the library or a path
         *
         * For a texture made from pixels (`IRenderer::CreateTexture()`). The part of it comes from the sprite (`spriteId`), else the
         * whole texture. A change of `spriteId` or `texturePath` of the effect loads the sprite again and drops this texture. This texture is never
         * replaced by an evict of the cache.
         */
        void SetTexture(IntrusivePtr<ITexture> texture);

    protected:
        void OnEnabledChanged() override;

    private:
        void OnUpdate(const SceneEvents::SceneUpdateEvent& e);
        void OnAction(const InputEvents::ActionEvent& e);
        // The texture is a GPU object, and components outlive the renderer: it goes when the application cleans up
        void OnApplicationCleanUp();

        /// Loads the texture of the effect's sprite or path. `OnUpdate` calls it again when the effect names another one, and when the cache no
        /// longer holds the loaded texture (an Accept or a switch of the Generate panel evicted the path); a texture of `SetTexture` is not checked
        void ResolveSprite();
        void ReservePools();
        /// What an update needs before it steps the simulation: a changed or evicted sprite loaded again, the pool for the effect
        void PrepareToStep();
        [[nodiscard]] Rect NodeRect() const;

        ParticleSimulation _simulation;
        ResourceHandle<ITexture> _texture;
        Rect _source{};                ///< the part of the texture in pixels; empty is the whole texture
        PoolString _resolvedSpriteId;  ///< the `spriteId` and `texturePath` the texture was loaded for
        PoolString _resolvedTexturePath;
        PoolString _loadedPath;  ///< the path `_texture` was loaded from; empty for none or a `SetTexture` one
        bool _resolved = false;
        size_t _parallelMinParticles;      ///< the live count from which `OnDraw` builds in parallel; 0 never
        int32_t _reservedParticles = 0;    ///< the pool size reserved so far
        Vector<GeometryVertex> _vertices;  ///< scratch of `OnDraw`, reserved with the pool
        Vector<int> _indices;
    };

}  // namespace BECore
