#include "DemoMeadowComponent.h"

#include <BECore/GameManager/CoreManager.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Scene/SceneNodePath.h>
#include <BECore/Scene/Spatial/ModelScatterComponent.h>
#include <BECore/Scene/Spatial/WindComponent.h>
#include <BECore/UI/UIValueText.h>
#include <BECore/UI/UIVars.h>
#include <Demo/DemoNames.h>
#include <Events/InputEvents.h>
#include <Events/SceneEvents.h>
#include <Generated/DemoMeadowComponent.gen.hpp>

namespace BECore::Demo {

    namespace {

        void ForEachField(const SceneNode& node, FunctionRef<void(ModelScatterComponent&)> visit) {
            for (const auto& child : node.GetChildren()) {
                if (const auto field = child->GetComponent<ModelScatterComponent>()) {
                    visit(*field);
                }
            }
        }

        void PublishValue(PoolString variable, float value, Optional<float>& published) {
            if (published != value) {
                published = value;
                CoreManager::GetUIVars().Set(variable, value);
            }
        }

    }  // namespace

    void DemoMeadowComponent::OnAttached() {
        SubscribeInScene<SceneEvents::SceneUpdateEvent, &DemoMeadowComponent::OnUpdate>(this);
        SubscribeInScene<InputEvents::ActionEvent, &DemoMeadowComponent::OnAction>(this);
    }

    void DemoMeadowComponent::OnUpdate(const SceneEvents::SceneUpdateEvent&) {
        Publish();
    }

    void DemoMeadowComponent::OnAction(const InputEvents::ActionEvent& e) {
        const Optional<float> value = UIText::ParseFiniteFloat(e.value.ToStringView());
        if (!value) {
            return;
        }
        if (e.action == DemoMeadowNames::windAction) {
            if (const auto wind = FindWind()) {
                wind->_strength = *value;
            }
        } else if (e.action == DemoMeadowNames::densityAction) {
            ForEachField(GetNode(), [density = *value](ModelScatterComponent& field) { field._density = density; });
        } else if (e.action == DemoMeadowNames::distanceAction) {
            ForEachField(GetNode(), [distance = *value](ModelScatterComponent& field) { field._drawDistance = distance; });
        } else {
            return;
        }
        Publish();
    }

    IntrusivePtr<WindComponent> DemoMeadowComponent::FindWind() {
        const auto found = FindSceneNodeByPath(GetScene().GetRootNode(), _windNode.ToStringView(), _pathSegment);
        return found && *found ? (*found)->GetComponent<WindComponent>() : IntrusivePtr<WindComponent>();
    }

    IntrusivePtr<ModelScatterComponent> DemoMeadowComponent::FindFirstField() const {
        for (const auto& child : GetNode().GetChildren()) {
            if (auto field = child->GetComponent<ModelScatterComponent>()) {
                return field;
            }
        }
        return {};
    }

    void DemoMeadowComponent::Publish() {
        if (const auto wind = FindWind()) {
            PublishValue(DemoMeadowNames::windVar, wind->_strength, _publishedWind);
        }
        if (const auto field = FindFirstField()) {
            PublishValue(DemoMeadowNames::densityVar, field->_density, _publishedDensity);
            PublishValue(DemoMeadowNames::distanceVar, field->_drawDistance, _publishedDistance);
        }
    }

}  // namespace BECore::Demo
