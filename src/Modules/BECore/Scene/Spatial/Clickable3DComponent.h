#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Scene/Spatial/PointerTarget3DComponent.h>

namespace BECore {

    /**
     * @brief A 3D node that emits InputEvents::ActionEvent(_actionName) when one of its meshes or models is pressed: a ClickableComponent of 3D
     *
     * It holds the press as that does, so game code gets no raw down on it. With an empty action it takes nothing.
     */
    class Clickable3DComponent : public PointerTarget3DComponent {
        BE_CLASS(Clickable3DComponent, ICON = mouse - pointer - click, CATEGORY = logic)
    public:
        Clickable3DComponent() = default;
        ~Clickable3DComponent() override = default;

        BE_REFLECT_FIELD PoolString _actionName;

        void OnPropertyWritten(StringView field) override;
        bool WantsInspectorWrites() const override {
            return true;
        }

    protected:
        void OnTargetAttached() override;
        [[nodiscard]] bool ContainsOutputPoint(float outputX, float outputY) const override;
        bool OnPointerPress(const PointerEvent& event) override;

    private:
        /// Puts a non-empty _actionName into the ActionsLibrary
        void RegisterAction();
    };

}  // namespace BECore
