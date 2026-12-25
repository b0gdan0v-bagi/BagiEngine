#pragma once

#include <BECore/Scene/SceneSystem.h>
#include <Stress/StressSettings.h>
#include <Stress/StressState.h>
#include <cstdint>

namespace BECore {
    class Scene;
}

namespace BECore::Stress {

    class StressStateComponent;

    /**
     * @brief What the stress scenes show and read: the settings, the state and the two counters the scenes and the run share. Plain data, no scene.
     *
     * Owned by the StressGame of BagiStress, or by a StressStateComponent in a scene of another game (BagiDemo). The scene components find it with
     * FindStressContext() and never ask which game owns it.
     */
    class StressContext {
    public:
        StressContext() = default;
        explicit StressContext(const StressSettings& settings) : _settings(settings), _state(_settings) {}

        const StressSettings& GetSettings() const {
            return _settings;
        }

        StressState& GetState() {
            return _state;
        }

        const StressState& GetState() const {
            return _state;
        }

        /// False while a physics scene (`physics`, `physics3d`) has not yet reached the state to measure with what is shown now; true in every other scene
        bool IsReadyToMeasure() const {
            return !IsPhysicsScene(_state.GetScene()) || _readyVersion == _state.Version();
        }

        /// A physics scene reached it with the state of version @p version; a later change of the state makes it not ready again
        void SetReadyToMeasure(uint64_t version) {
            _readyVersion = version;
        }

        /// Asks the scene `rmlui` to load its documents again; the scene compares GetRmlUiReloadRequests() with the number it has served
        void ReloadRmlUiDocuments() {
            ++_rmlUiReloadRequests;
        }

        uint32_t GetRmlUiReloadRequests() const {
            return _rmlUiReloadRequests;
        }

    private:
        uint32_t _rmlUiReloadRequests = 0;
        uint64_t _readyVersion = 0;  // 0 is never a version of the state
        StressSettings _settings;
        StressState _state;
    };

    /**
     * @brief The context a StressStateComponent registered in its scene; the plain pointer is dropped by the component's `OnDetached()`
     *
     * The scene owns the system, so it outlives the components' `OnDetached()` calls of a dying scene.
     */
    class StressSceneSystem final : public SceneSystem {
    public:
        explicit StressSceneSystem(Scene& /*scene*/) {}

        /// Keeps no positions, only who registered the context
        void OnOriginShift(const OriginShift& /*shift*/) override {}

        /// False, and nothing changed, while another context is registered
        bool Register(StressStateComponent& owner, StressContext& context);
        void Unregister(const StressContext& context);

        StressContext* GetContext() const {
            return _context;
        }

        /// The component that owns the registered context; null with none
        StressStateComponent* GetOwner() const {
            return _owner;
        }

    private:
        StressContext* _context = nullptr;
        StressStateComponent* _owner = nullptr;
    };

    /**
     * @brief The context the stress components of @p scene use: the active StressGame's first, else the one of the StressStateComponent registered in
     * the scene, else null (the component then does nothing)
     *
     * The active game is asked first by the lookup StressGame::GetActive() makes, so a frame of BagiStress asks nothing more.
     */
    StressContext* FindStressContext(const Scene& scene);

    /**
     * @brief Lets go of what the stress components of @p scene run outside it, for a game that stops showing the scene
     *
     * The tweens of `StressEntities` are on the global TweenManager and would keep moving nodes of a scene that is not shown. They are cancelled and
     * the nodes go; the scene builds them again at its next update. The other stress scenes run only while they are the active scene (the physics
     * world steps in the scene's fixed update), so they have nothing to let go of. Looks for the components on the root's children, where the shipped
     * scenes put them. The scene `StressRmlUi` makes RmlUi documents, which are contexts of a runtime that is global to the process: they are removed
     * too (StressRmlUiComponent::Release()), so a game that shows another scene keeps none of them, and the runtime goes with the last one.
     */
    void ReleaseStressScene(Scene& scene);

}  // namespace BECore::Stress
