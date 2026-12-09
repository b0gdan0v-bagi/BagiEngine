#include "DemoStressPanelComponent.h"

#include <BECore/GameManager/CoreManager.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/UI/UICanvasComponent.h>
#include <BECore/UI/UISliderComponent.h>
#include <BECore/UI/UIVars.h>
#include <Demo/DemoNames.h>
#include <Events/SceneEvents.h>
#include <Generated/DemoStressPanelComponent.gen.hpp>
#include <Stress/StressContext.h>

namespace BECore::Demo {

    namespace {

        constexpr float kSliderMin = 1.0f;

    }  // namespace

    void DemoStressPanelComponent::OnAttached() {
        SubscribeInScene<SceneEvents::SceneUpdateEvent, &DemoStressPanelComponent::OnUpdate>(this);
    }

    void DemoStressPanelComponent::OnUpdate(const SceneEvents::SceneUpdateEvent&) {
        const DemoStressScene* const row = DemoStressNames::Find(GetScene().GetName());
        const Stress::StressContext* const context = Stress::FindStressContext(GetScene());
        if (row == nullptr || context == nullptr) {
            return;
        }
        CoreManager::GetUIVars().Set(DemoStressNames::countVar, context->GetState().GetCount());

        const auto canvas = GetNode().GetComponent<UICanvasComponent>();
        UIElement* const element = canvas ? canvas->GetRoot().FindByName(DemoStressNames::countElement) : nullptr;
        UISliderComponent* const slider = element ? element->GetComponent<UISliderComponent>() : nullptr;
        const auto cap = static_cast<float>(row->cap);
        if (slider != nullptr && (slider->minValue != kSliderMin || slider->maxValue != cap)) {
            slider->minValue = kSliderMin;
            slider->maxValue = cap;
            canvas->Invalidate();
        }
    }

}  // namespace BECore::Demo
