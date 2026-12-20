#pragma once

#include <BECore/Scene/IComponent.h>
#include <BECore/Types/Types.h>
#include <Physics/Components/RopeComponent.h>

namespace BECore::AnimationEvents {
    struct AnimationClipEvent;
}  // namespace BECore::AnimationEvents

namespace BECore::Demo {

    /**
     * @brief Hands the free end of the rope on its node from one smoker of the showcase to another
     *
     * The animator of the player who takes the hose names the moment in its `events` (DemoShowcaseNames::takeHoseEvent): the rope's `end` then
     * becomes the pin of `_hands` whose node is that animator's, so the rope goes over in its `switchSeconds`.
     */
    class DemoHoseHandOverComponent : public IComponent {
        BE_CLASS(DemoHoseHandOverComponent, ICON = spline, CATEGORY = logic)
    public:
        DemoHoseHandOverComponent() = default;
        ~DemoHoseHandOverComponent() override = default;

        BE_REFLECT_FIELD BE_FIELD_ATTRS(tooltip("How the hose is held by each of those who take it")) Vector<RopePin> _hands;

        bool HasOnDraw() const override {
            return false;
        }

        void OnAttached() override;

    private:
        void OnClipEvent(const AnimationEvents::AnimationClipEvent& e);
    };

}  // namespace BECore::Demo
