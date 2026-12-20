#include "DemoHoseHandOverComponent.h"

#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneNodePath.h>
#include <Demo/DemoNames.h>
#include <Events/AnimationEvents.h>
#include <Generated/DemoHoseHandOverComponent.gen.hpp>

namespace BECore::Demo {

    void DemoHoseHandOverComponent::OnAttached() {
        SubscribeInScene<AnimationEvents::AnimationClipEvent, &DemoHoseHandOverComponent::OnClipEvent>(this);
    }

    void DemoHoseHandOverComponent::OnClipEvent(const AnimationEvents::AnimationClipEvent& e) {
        if (e.event != DemoShowcaseNames::takeHoseEvent) {
            return;
        }
        const IntrusivePtr<RopeComponent> rope = GetNode().GetComponent<RopeComponent>();
        if (!rope) {
            return;
        }
        String segmentBuffer;
        for (const RopePin& hand : _hands) {
            const auto node = FindSceneNodeByPath(GetScene().GetRootNode(), hand.node, segmentBuffer);
            if (node && *node == e.node) {
                rope->SetEnd(hand);
                return;
            }
        }
    }

}  // namespace BECore::Demo
