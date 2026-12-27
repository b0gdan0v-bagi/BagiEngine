#pragma once

#include <BECore/Math/Color.h>
#include <BECore/Math/Rect.h>
#include <BECore/Math/Vec2.h>
#include <BECore/Particles/ParticleEffect.h>
#include <BECore/Particles/ParticleSimulation.h>
#include <BECore/Renderer/ITexture.h>
#include <BECore/Resource/ResourceHandle.h>
#include <BECore/Scene/IComponent.h>
#include <BECore/Utils/FunctionRef.h>

namespace BECore {

    namespace InputEvents {
        struct ActionEvent;
    }  // namespace InputEvents

    namespace SceneEvents {
        struct SceneUpdateEvent;
    }  // namespace SceneEvents

    /**
     * @brief What the particle emitters of a scene share, whatever their dimension: the effect, its simulation and sprite, the update
     * by game time and the frames it asks for (`Particles/CLAUDE.md`, "The component").
     *
     * Updates by game time (the sum of `SceneUpdateEvent::deltaTime`, so a held frame moves nothing). The effect is read on every
     * update, so an edit in the inspector takes effect at once without a restart. A derived class says where the emitter is and how
     * its particles reach the screen. `SceneNode::GetComponent<T>()` matches the exact type, so a caller names a concrete emitter.
     */
    class ParticleEmitterBaseComponent : public IComponent {
        BE_CLASS(ParticleEmitterBaseComponent, CATEGORY = animation)
    public:
        ParticleEmitterBaseComponent();
        ~ParticleEmitterBaseComponent() override = default;

        static constexpr int32_t kEffectBurstCount = -1;  ///< the `count` of a burst that means the effect's own `burstCount`

        BE_REFLECT_FIELD ParticleEffect _effect;
        BE_REFLECT_FIELD bool _playOnStart = true;  ///< `Play()` when the component is attached; the first update then fires a one-shot effect
        BE_REFLECT_FIELD PoolString _burstAction;   ///< an `InputEvents::ActionEvent` of this name bursts the effect's `burstCount` at the node; empty is none

        void OnAttached() override;
        void CollectAssets(Vector<PoolString>& assets) const override;

        /// Restart the schedule (a one-shot effect fires at the next update); the live particles stay and finish
        BE_FUNCTION void Play();

        /// `Play` for the next update only (`ParticleSimulation::PlayOneStep`)
        BE_CPP_ONLY("engine: a Particle sub-track that a step jumps over") void PlayOneStep();

        /// No new particles; the live ones finish
        BE_FUNCTION void Stop();

        /// Stop and remove every live particle
        BE_FUNCTION void Clear();

        /**
         * @brief Advance the emitter by @p dt seconds with no scene update (the editor's preview)
         *
         * In the Edit state no scene update runs, so the Particle Editor is the caller. Does the work of an update (a changed sprite is loaded, the
         * pool is reserved, the simulation steps) and nothing the update does for the main loop: it asks for no frame, and a decorative effect is stepped
         * also while the frame loop holds decorative loops. A disabled emitter does nothing, as it is frozen in a scene.
         */
        BE_CPP_ONLY("tools and tests: the preview of the Particle Editor") void AdvancePreview(float dt);

        /**
         * @brief Put the emitter back in the state `OnAttached` leaves: no live particle, and `Play()` when `_playOnStart`, else `Stop()`
         *
         * Not `Clear()`: that one leaves a one-shot consumed, and a Play session that starts on these objects (they go on as the game) must fire it as
         * an untouched scene would. The editor calls it when a preview ends.
         */
        BE_CPP_ONLY("tools and tests: the preview of the Particle Editor") void ResetPreview();

        /**
         * The picture is built through `TaskManager::ParallelFor` when at least @p minParticles are alive, on the calling thread below
         * that. 0 never goes parallel. The picture is byte-equal either way; a game's switch and a test hook.
         */
        BE_CPP_ONLY("tools and tests: the threshold of the parallel build") void SetParallelMinParticles(size_t minParticles);

        BE_FUNCTION [[nodiscard]] bool IsEmitting() const {
            return _simulation.IsEmitting();
        }

        BE_CPP_ONLY("a call carries no size_t") [[nodiscard]] size_t GetLiveCount() const {
            return _simulation.GetLiveCount();
        }

        /// Whether the frame loop has to keep running for this emitter (`ParticleSimulation::NeedsFrames`); never while it is disabled, which freezes it
        BE_CPP_ONLY("engine: the emitter's update and the editor's viewport") [[nodiscard]] bool NeedsFrames() const {
            return IsEnabled() && _simulation.NeedsFrames();
        }

        BE_CPP_ONLY("a call carries no ParticleSimulation") [[nodiscard]] const ParticleSimulation& GetSimulation() const {
            return _simulation;
        }

        /**
         * @brief Draw the particles with a texture that does not come from the library or a path
         *
         * For a texture made from pixels (`IRenderer::CreateTexture()`). The part of it comes from the sprite (`spriteId`), else the
         * whole texture. A change of `spriteId` or `texturePath` of the effect loads the sprite again and drops this texture. This texture is never
         * replaced by an evict of the cache.
         */
        BE_CPP_ONLY("a call carries no ITexture") void SetTexture(IntrusivePtr<ITexture> texture);

    protected:
        void OnEnabledChanged() override;

        /// Step `_simulation` by @p dt seconds with the emitter where its node is now
        virtual void StepSimulation(float dt) = 0;

        /// Room for the picture of @p maxParticles; called when the pool grows
        virtual void ReserveGeometry(int32_t maxParticles) = 0;

        /// What `burstAction` does: the effect's `burstCount` at the node
        virtual void BurstByAction() = 0;

        /// Room in the pool and the picture for the effect's `maxParticles`; allocates only when it grew
        void ReservePools();

        /// Run @p build over ranges that cover `[0, count)`, on several threads from the threshold of `SetParallelMinParticles` on
        void BuildInRanges(size_t count, FunctionRef<void(size_t begin, size_t end)> build) const;

        /// Null draws plain squares
        [[nodiscard]] ITexture* GetTexture() const {
            return _texture.Get();
        }

        /// In pixels; zero without a texture
        [[nodiscard]] Vec2 GetTextureSize() const;

        /// The part of `GetTexture()` in pixels; empty is the whole texture
        [[nodiscard]] const Rect& GetSourceRect() const {
            return _source;
        }

        ParticleSimulation _simulation;

    private:
        void OnUpdate(const SceneEvents::SceneUpdateEvent& e);
        void OnAction(const InputEvents::ActionEvent& e);
        // The texture is a GPU object, and components outlive the renderer: it goes when the application cleans up
        void OnApplicationCleanUp();

        /// Loads the texture of the effect's sprite or path. `OnUpdate` calls it again when the effect names another one, when the library's entry
        /// of the sprite names another file or rect, and when the cache no longer holds the loaded texture (an Accept or a switch of the Generate
        /// panel evicted the path); a texture of `SetTexture` is not checked
        void ResolveSprite();
        /// Whether the library changed since the last look and the entry of the loaded sprite now names another file or rect
        [[nodiscard]] bool TakeEntryMove();
        /// What an update needs before it steps the simulation: a changed or evicted sprite loaded again, the pool for the effect
        void PrepareToStep();

        ResourceHandle<ITexture> _texture;
        Rect _source{};
        PoolString _resolvedSpriteId;  ///< the `spriteId` and `texturePath` the texture was loaded for
        PoolString _resolvedTexturePath;
        PoolString _loadedPath;          ///< the path `_texture` was loaded from; empty for none or a `SetTexture` one
        size_t _parallelMinParticles;    ///< the live count from which the picture is built in parallel; 0 never
        int32_t _reservedParticles = 0;  ///< the pool size reserved so far
        uint32_t _libraryRevision = 0;   ///< `TextureLibrary::GetRevision` at the last look at the entry
    };

}  // namespace BECore
