#pragma once

#include <BECore/Animation/ScopedTween.h>
#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/Scene/IComponent.h>
#include <BECore/Types/Types.h>
#include <Stress/EntityField.h>
#include <cstddef>
#include <cstdint>

namespace BECore::SceneEvents {
    struct SceneUpdateEvent;
}

namespace BECore::Stress {

    /**
     * @brief The scene `StressEntities`: `StressState::GetCount()` child nodes of this node, each with a `TransformComponent` and one looping
     *        tween that moves it on a circle of its own. Unless `_markers` is set no node has a renderer component, so the scene's draw list is empty and
     *        the scene costs the update of the nodes and the tweens.
     *
     * The nodes are made like `StressSpritesComponent`'s, when `StressState::Version()` moved. The tween is a `TweenManager::Loop`, so a frame
     * with an unchanged count starts no tween and allocates nothing.
     * A shrink resets the tail's tweens first (rule 8 of `Animation/CLAUDE.md`: the setter must not outlive what it writes). Every `kSpinEvery`th
     * node also gets a rotation from `SceneUpdateEvent`.
     * With `_markers` every node also carries a `RectComponent` and a `QuadRendererComponent`, a dot or, for the turning nodes, a bar, so the scene can be seen
     * (the demo's copy); the nodes are made again when the flag changes. Does nothing without a stress context (`FindStressContext`).
     */
    class StressEntitiesComponent : public IComponent {
        BE_CLASS(StressEntitiesComponent, CATEGORY = logic)
    public:
        StressEntitiesComponent() = default;
        ~StressEntitiesComponent() override = default;
        bool HasOnDraw() const override {
            return false;
        }

        void OnAttached() override;

        /// Cancels every tween and removes the nodes, so nothing of the scene runs while it is not shown; the next update builds them again
        void Release();

        BE_REFLECT_FIELD BE_FIELD_ATTRS(tooltip("Each node also draws a small coloured quad (a bar on the turning ones); off, the scene draws nothing")) bool _markers = false;

        /// The nodes made so far (a test counts them)
        size_t GetEntityCount() const {
            return _entities.size();
        }

    private:
        struct Entity {
            IntrusivePtr<SceneNode> node;
            IntrusivePtr<TransformComponent> transform;
            ScopedTween tween;
        };

        void OnUpdate(const SceneEvents::SceneUpdateEvent& event);

        /// Brings the nodes to @p count: appends or removes from the tail
        void Rebuild(uint32_t count);
        void StartTween(uint32_t index);

        Vector<Entity> _entities;
        FieldView _view;
        uint64_t _builtVersion = 0;  // the StressState version the nodes were last brought to; 0 is never a version
        bool _builtMarkers = false;  // the `_markers` the nodes were made with
    };

}  // namespace BECore::Stress
