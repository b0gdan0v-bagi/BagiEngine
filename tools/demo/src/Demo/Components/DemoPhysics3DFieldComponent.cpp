#include "DemoPhysics3DFieldComponent.h"

#include <BECore/GameManager/CoreManager.h>
#include <BECore/Renderer/Render3D/Camera3D.h>
#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Scene/Spatial/SceneSpatialSystem.h>
#include <Demo/DemoNames.h>
#include <EASTL/algorithm.h>
#include <Events/InputEvents.h>
#include <Events/SceneEvents.h>
#include <Generated/DemoPhysics3DFieldComponent.gen.hpp>
#include <cmath>

namespace BECore::Demo {

    namespace {

        constexpr int32_t kStepsPerObject = 6;
        /// Where the action pours, over the field: on the ramp, so what falls rolls down it
        constexpr Vec2 kActionPoint{0.0f, -3.0f};
        /// The places of a portion about its point, in turn, in whole metres: a metre apart, more than the widest object, so none starts inside another
        constexpr Array<Vec2, 9> kPlaces{Vec2{0.0f, 0.0f}, Vec2{1.0f, 0.0f},   Vec2{-1.0f, 0.0f}, Vec2{0.0f, 1.0f}, Vec2{0.0f, -1.0f},
                                         Vec2{1.0f, 1.0f}, Vec2{-1.0f, -1.0f}, Vec2{1.0f, -1.0f}, Vec2{-1.0f, 1.0f}};
        constexpr int32_t kKindCount = 7;

        /// The kind of the @p poured-th object of a portion: seven kinds in turn against nine places, so the same kind meets every place in time
        PoolString KindOf(int32_t poured) {
            switch (poured % kKindCount) {
                case 1:
                    return DemoPhysics3DNames::cratePrefab;
                case 2:
                case 6:
                    return DemoPhysics3DNames::pillPrefab;
                case 3:
                case 5:
                    return DemoPhysics3DNames::crystalPrefab;
                default:
                    return DemoPhysics3DNames::ballPrefab;
            }
        }

        bool IsObject(const IntrusivePtr<SceneNode>& child) {
            return child->IsGenerated();
        }

    }  // namespace

    void DemoPhysics3DFieldComponent::OnTargetAttached() {
        SubscribeInScene<InputEvents::ActionEvent, &DemoPhysics3DFieldComponent::OnAction>(this);
        SubscribeInScene<SceneEvents::SceneFixedUpdateEvent, &DemoPhysics3DFieldComponent::OnFixedUpdate>(this);
    }

    bool DemoPhysics3DFieldComponent::OnPointerPress(const PointerEvent& event) {
        if (event.button != SDL_BUTTON_LEFT) {
            return false;
        }
        const Optional<Vec2> point = FindPointUnder(event.outputX, event.outputY);
        if (!point) {
            return false;
        }
        Pour(*point);
        return true;
    }

    Optional<Vec2> DemoPhysics3DFieldComponent::FindPointUnder(float outputX, float outputY) const {
        const Scene& scene = GetScene();
        const SceneSpatialSystem* const system = scene.FindSystem<SceneSpatialSystem>();
        const Vec2 output = scene.GetDrawOutputSize();
        const Optional<Camera3D> eye = system ? system->FindViewCamera() : Optional<Camera3D>();
        if (!eye || !(output.x > 0.0f && output.y > 0.0f)) {
            return std::nullopt;
        }
        // The same map of a pixel to the picture as the pick of the scene's system
        const Vec2 ndc{2.0f * outputX / output.x - 1.0f, 1.0f - 2.0f * outputY / output.y};
        const Ray3 ray = eye->MakeRay(ndc, output.x / output.y);
        if (!(ray.direction.y < 0.0f) || !(ray.origin.y > _groundHeight)) {
            return std::nullopt;
        }
        const Vec3 hit = ray.PointAt((_groundHeight - ray.origin.y) / ray.direction.y);
        return Vec2{std::floor(hit.x), std::floor(hit.z)};
    }

    void DemoPhysics3DFieldComponent::OnAction(const InputEvents::ActionEvent& e) {
        if (e.action == DemoPhysics3DNames::portionAction) {
            Pour(kActionPoint);
        }
    }

    void DemoPhysics3DFieldComponent::OnFixedUpdate(const SceneEvents::SceneFixedUpdateEvent&) {
        if (_stepsLeft > 0) {
            --_stepsLeft;
        } else if (_waiting > 0) {
            --_waiting;
            _stepsLeft = kStepsPerObject - 1;
            DropObject();
        }
    }

    void DemoPhysics3DFieldComponent::Pour(Vec2 point) {
        if (_waiting == 0) {
            _poured = 0;
        }
        _point = point;
        // No more waits than the field can hold
        _waiting += eastl::clamp(_portion, 0, eastl::max(eastl::max(_maxObjects, 0) - _waiting, 0));
    }

    void DemoPhysics3DFieldComponent::DropObject() {
        if (!_loader) {
            _loader = MakeFileSystemNodeLoader(CoreManager::GetFileSystem());
        }
        pugi::xml_document reference;
        reference.append_child(kNodeElementName.data()).append_attribute(kNodeRefAttribute.data()).set_value(KindOf(_poured).CStr());
        const IntrusivePtr<SceneNode> object = GetScene().InstantiateNode(reference.document_element(), _loader, &GetNode());
        if (!object) {
            _waiting = 0;  // InstantiateNode() has said why; the next object would fail the same way
            return;
        }
        if (const auto transform = object->GetComponent<TransformComponent>()) {
            const Vec2 place = _point + kPlaces[_poured % kPlaces.size()];
            // Inside the walls, so that no object starts in one or past it
            transform->SetPosition({eastl::clamp(place.x, -_reach, _reach), _spawnHeight, eastl::clamp(place.y, -_reach, _reach)});
        }
        ++_poured;
        RemoveOverCap();
    }

    void DemoPhysics3DFieldComponent::RemoveOverCap() {
        SceneNode& field = GetNode();
        const auto& children = field.GetChildren();
        // Counted from the tree and not from a list of this component's, which a Stop of Play would leave stale
        for (auto objects = eastl::count_if(children.begin(), children.end(), IsObject); objects > eastl::max(_maxObjects, 0); --objects) {
            const IntrusivePtr<SceneNode> oldest = *eastl::find_if(children.begin(), children.end(), IsObject);
            field.RemoveChild(oldest.Get());
        }
    }

}  // namespace BECore::Demo
