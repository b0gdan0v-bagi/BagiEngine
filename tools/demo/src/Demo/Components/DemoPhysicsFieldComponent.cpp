#include "DemoPhysicsFieldComponent.h"

#include <BECore/GameManager/CoreManager.h>
#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/Scene/NodeBox.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneNode.h>
#include <Demo/DemoNames.h>
#include <EASTL/algorithm.h>
#include <Events/InputEvents.h>
#include <Events/SceneEvents.h>
#include <Generated/DemoPhysicsFieldComponent.gen.hpp>
#include <cmath>

namespace BECore::Demo {

    namespace {

        constexpr int32_t kStepsPerBall = 3;
        /// Where the action pours, in the box of the field: near the top, where no obstacle stands
        constexpr Vec2 kActionPoint{450.0f, 30.0f};
        /// Where the balls of a portion start about its point, in turn. Whole units, and far enough apart that a ball does not start inside the one before it
        constexpr Array<float, 5> kSpread{0.0f, 24.0f, -24.0f, 48.0f, -48.0f};

        bool IsBall(const IntrusivePtr<SceneNode>& child) {
            return child->IsGenerated();
        }

    }  // namespace

    void DemoPhysicsFieldComponent::OnTargetAttached() {
        SubscribeInScene<InputEvents::ActionEvent, &DemoPhysicsFieldComponent::OnAction>(this);
        SubscribeInScene<SceneEvents::SceneFixedUpdateEvent, &DemoPhysicsFieldComponent::OnFixedUpdate>(this);
    }

    bool DemoPhysicsFieldComponent::OnPointerPress(const PointerEvent& event) {
        if (event.button != SDL_BUTTON_LEFT) {
            return false;
        }
        const Optional<NodeBox> box = FindNodeBox(GetNode());
        const Optional<Affine2D> sceneToBox = box ? box->GetSceneToBox() : Optional<Affine2D>();
        if (!sceneToBox) {
            return false;
        }
        const Vec2 point = sceneToBox->TransformPoint({event.sceneX, event.sceneY});
        Pour({std::floor(point.x), std::floor(point.y)});
        return true;
    }

    void DemoPhysicsFieldComponent::OnAction(const InputEvents::ActionEvent& e) {
        if (e.action == DemoPhysicsNames::portionAction) {
            Pour(kActionPoint);
        }
    }

    void DemoPhysicsFieldComponent::OnFixedUpdate(const SceneEvents::SceneFixedUpdateEvent&) {
        if (_stepsLeft > 0) {
            --_stepsLeft;
        } else if (_waiting > 0) {
            --_waiting;
            _stepsLeft = kStepsPerBall - 1;
            DropBall();
        }
    }

    void DemoPhysicsFieldComponent::Pour(Vec2 point) {
        if (_waiting == 0) {
            _poured = 0;
        }
        _point = point;
        // No more waits than the field can hold
        _waiting += eastl::clamp(_portion, 0, eastl::max(eastl::max(_maxBalls, 0) - _waiting, 0));
    }

    void DemoPhysicsFieldComponent::DropBall() {
        SceneNode& field = GetNode();
        const Optional<Vec2> fieldSize = GetNodeSize(field);
        if (!fieldSize) {
            _waiting = 0;
            return;
        }
        if (!_loader) {
            _loader = MakeFileSystemNodeLoader(CoreManager::GetFileSystem());
        }
        pugi::xml_document reference;
        reference.append_child(kNodeElementName.data()).append_attribute(kNodeRefAttribute.data()).set_value(PoolString(DemoPhysicsNames::ballPrefab).CStr());
        const IntrusivePtr<SceneNode> ball = GetScene().InstantiateNode(reference.document_element(), _loader, &field);
        if (!ball) {
            _waiting = 0;  // InstantiateNode() has said why; the next ball would fail the same way
            return;
        }
        if (const auto transform = ball->GetComponent<TransformComponent>()) {
            const Vec2 size = GetNodeSize(*ball).value_or(Vec2());
            const Vec2 corner = _point + Vec2(kSpread[_poured % kSpread.size()], 0.0f) - size * 0.5f;
            // Inside the field, so that no ball starts in a wall or past it
            transform->SetPosition2D({eastl::max(0.0f, eastl::min(corner.x, fieldSize->x - size.x)), eastl::max(0.0f, eastl::min(corner.y, fieldSize->y - size.y))});
        }
        ++_poured;
        RemoveOverCap();
    }

    void DemoPhysicsFieldComponent::RemoveOverCap() {
        SceneNode& field = GetNode();
        const auto& children = field.GetChildren();
        // Counted from the tree and not from a list of this component's, which a Stop of Play would leave stale
        for (auto balls = eastl::count_if(children.begin(), children.end(), IsBall); balls > eastl::max(_maxBalls, 0); --balls) {
            const IntrusivePtr<SceneNode> oldest = *eastl::find_if(children.begin(), children.end(), IsBall);
            field.RemoveChild(oldest.Get());
        }
    }

}  // namespace BECore::Demo
