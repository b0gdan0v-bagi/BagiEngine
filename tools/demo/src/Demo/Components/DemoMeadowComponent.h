#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Scene/IComponent.h>
#include <BECore/Types/Types.h>

namespace BECore {

    class ModelScatterComponent;
    class WindComponent;

    namespace InputEvents {
        struct ActionEvent;
    }  // namespace InputEvents

    namespace SceneEvents {
        struct SceneUpdateEvent;
    }  // namespace SceneEvents

}  // namespace BECore

namespace BECore::Demo {

    /**
     * @brief The state behind the three sliders of the meadow's panel: the strength of the wind, and the density and draw distance of the plants.
     *
     * The plants are the ModelScatterComponents of its node's children; a field elsewhere in the scene is not driven. A slider's action writes
     * every one of them. The variables follow the fields and not the sliders, so a value written by `scene_set` or the inspector shows on the panel
     * too; where the fields differ, the first one speaks for them.
     */
    class DemoMeadowComponent : public IComponent {
        BE_CLASS(DemoMeadowComponent, ICON = sliders - horizontal)
    public:
        DemoMeadowComponent() = default;
        ~DemoMeadowComponent() override = default;

        BE_REFLECT_FIELD BE_FIELD_ATTRS(tooltip("The path from the scene root of the node with the WindComponent that the wind slider drives")) PoolString _windNode;

        bool HasOnDraw() const override {
            return false;
        }

        void OnAttached() override;

    private:
        void OnUpdate(const SceneEvents::SceneUpdateEvent& e);
        void OnAction(const InputEvents::ActionEvent& e);
        [[nodiscard]] IntrusivePtr<WindComponent> FindWind();
        [[nodiscard]] IntrusivePtr<ModelScatterComponent> FindFirstField() const;
        /// Publishes the values that differ from the published ones
        void Publish();

        Optional<float> _publishedWind;
        Optional<float> _publishedDensity;
        Optional<float> _publishedDistance;
        String _pathSegment;  // kept so that the lookup of every frame allocates nothing
    };

}  // namespace BECore::Demo
