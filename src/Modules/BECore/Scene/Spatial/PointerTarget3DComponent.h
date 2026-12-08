#pragma once

#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Scene/Components/PointerTargetComponent.h>

namespace BECore {

    class SceneSpatialSystem;

    /**
     * @brief The base of a game's pointer targets in 3D: it takes the pointer where a mesh or model of its node, or of a node below, is the nearest
     * one (`Scene/Spatial/CLAUDE.md`, "Pointer targets").
     *
     * The callbacks, the press, the hover and the rules for a callback that destroys the component are those of PointerTargetComponent. What
     * differs is the place: it is asked after every 2D handler, and the pick of the camera stands where the clip and the shape do (SetShape()
     * is not read). A derived class that takes less overrides ContainsOutputPoint() and asks this one.
     *
     * OnDetached() is final, for the base's own work; a derived class overrides OnTargetDetached().
     */
    class PointerTarget3DComponent : public PointerTargetComponent {
        BE_CLASS(PointerTarget3DComponent, ICON = mouse - pointer - click, CATEGORY = logic)
    public:
        PointerTarget3DComponent() = default;
        ~PointerTarget3DComponent() override = default;

        bool IsSpatial() const override {
            return true;
        }
        void OnDetached() final;

    protected:
        /// The counterpart of OnTargetAttached(), called as IComponent::OnDetached() is
        virtual void OnTargetDetached() {}

        [[nodiscard]] bool ContainsOutputPoint(float outputX, float outputY) const override;

    private:
        void OnTargetRegistered() final;
        [[nodiscard]] int32_t GetTargetInputOrder() const final;
        [[nodiscard]] bool ContainsScenePoint(float /*sceneX*/, float /*sceneY*/) const final {
            return false;
        }

        SceneSpatialSystem* _system = nullptr;  // set while registered
    };

}  // namespace BECore
