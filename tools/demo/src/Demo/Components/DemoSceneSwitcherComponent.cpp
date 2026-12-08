#include "DemoSceneSwitcherComponent.h"

#include <BECore/GameManager/CoreManager.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/UI/UICanvasComponent.h>
#include <BECore/UI/UIDropdown.h>
#include <BECore/UI/UIInputClicker.h>
#include <BECore/UI/UITextComponent.h>
#include <BECore/UI/UIVars.h>
#include <Demo/DemoNames.h>
#include <Events/SceneEvents.h>
#include <Generated/DemoSceneSwitcherComponent.gen.hpp>

namespace BECore::Demo {

    namespace {

        /// Whether the options of @p dropdown are those of @p scenes, in their order
        bool Lists(const UIDropdown& dropdown, Span<const IntrusivePtr<Scene>> scenes) {
            if (dropdown.children.size() != scenes.size()) {
                return false;
            }
            for (size_t i = 0; i < scenes.size(); ++i) {
                if (dropdown.children[i]->name != scenes[i]->GetName()) {
                    return false;
                }
            }
            return true;
        }

        void MakeOptions(UIDropdown& dropdown, Span<const IntrusivePtr<Scene>> scenes) {
            const UITextComponent* header = dropdown.GetComponent<UITextComponent>();
            dropdown.children.clear();
            for (const auto& scene : scenes) {
                const PoolString name = scene->GetName();
                const IntrusivePtr<UIElement> option = dropdown.AddChild(name);
                option->color = dropdown.color;
                option->box = dropdown.box;
                option->style.fontSize = dropdown.style.fontSize;
                option->AddComponent<UIInputClicker>().value = name;
                UITextComponent& caption = option->AddComponent<UITextComponent>();
                caption.text = String(name.ToStringView());
                if (header) {
                    caption.textColor = header->textColor;
                    caption.align = header->align;
                    caption.verticalAlign = header->verticalAlign;
                    caption.wrap = header->wrap;
                    caption.overflow = header->overflow;
                }
            }
        }

    }  // namespace

    void DemoSceneSwitcherComponent::OnAttached() {
        SubscribeInScene<SceneEvents::SceneUpdateEvent, &DemoSceneSwitcherComponent::OnUpdate>(this);
    }

    void DemoSceneSwitcherComponent::OnUpdate(const SceneEvents::SceneUpdateEvent&) {
        // Updates run in the active scene alone, so the one variable all switchers read names the scene that shows
        CoreManager::GetUIVars().Set(DemoSwitcherNames::sceneVar, GetScene().GetName().ToStringView());

        const auto canvas = GetNode().GetComponent<UICanvasComponent>();
        UIElement* element = canvas ? canvas->GetRoot().FindByName(DemoSwitcherNames::element) : nullptr;
        UIDropdown* dropdown = element ? element->Cast<UIDropdown>() : nullptr;
        const auto scenes = CoreManager::GetSceneManager().GetScenes();
        if (dropdown && !Lists(*dropdown, scenes)) {
            MakeOptions(*dropdown, scenes);
            canvas->Invalidate();
        }
    }

}  // namespace BECore::Demo
