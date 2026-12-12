#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/PoolString/StaticPoolString.h>
#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/Scene/IComponent.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Types/Types.h>
#include <cstdint>

namespace BECore::SceneEvents {
    struct SceneUpdateEvent;
}

namespace BECore::Stress {

    /**
     * @brief The scene `StressCrowd`: `StressState::GetCount()` animated characters (`CrowdField`), each a child node with a
     * TransformComponent, a ModelRendererComponent and an AnimatorComponent, so the load is what a game would pay for them.
     *
     * Nodes are made and removed only when `StressState::Version()` moved. Camera, light and floor are the scene file's; the light loses its
     * shadow under `--stress-no-shadow`, and the scene's 3D passes draw what is out of view too under `--stress-no-culling`. Does nothing without
     * a stress context (`FindStressContext`).
     */
    class StressCrowdComponent : public IComponent {
        BE_CLASS(StressCrowdComponent, CATEGORY = animation)
    public:
        static constexpr auto defaultModel = "assets/models/crowd_figure.glb"_intern;

        StressCrowdComponent() = default;
        ~StressCrowdComponent() override = default;
        bool HasOnDraw() const override {
            return false;
        }

        void OnAttached() override;

        /// The file every character shows, for a test that has not the app's content mounted; before the first update
        void SetModelSource(PoolString model) {
            _model = model;
        }

    private:
        struct Character {
            IntrusivePtr<SceneNode> node;
            IntrusivePtr<TransformComponent> transform;
        };

        void OnUpdate(const SceneEvents::SceneUpdateEvent& event);
        void Rebuild(uint32_t count);
        void Spawn(uint32_t index, uint32_t count);
        void DropShadow();
        void DropCulling();

        Vector<Character> _characters;
        PoolString _model = defaultModel;
        uint64_t _builtVersion = 0;  // the StressState version the crowd was last brought to; 0 is never a version
    };

}  // namespace BECore::Stress
