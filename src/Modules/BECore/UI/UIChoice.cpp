#include "UIChoice.h"

#include <BECore/GameManager/CoreManager.h>
#include <BECore/UI/UIInputClicker.h>
#include <BECore/UI/UITextComponent.h>
#include <BECore/UI/UIVars.h>

namespace BECore::UIChoice {

    namespace {

        const String& EmptyText() {
            static const String none;
            return none;
        }

    }  // namespace

    bool IsOption(const UIElement& element) {
        return element.GetComponent<UIInputClicker>() != nullptr;
    }

    PoolString GetValue(const UIElement& element) {
        const UIInputClicker* clicker = element.GetComponent<UIInputClicker>();
        return clicker ? clicker->value : PoolString{};
    }

    const UIElement* FindCaptionElement(const UIElement& element) {
        if (element.GetComponent<UITextComponent>() != nullptr) {
            return &element;
        }
        for (const auto& child : element.children) {
            if (IsOption(*child)) {
                continue;  // another button: what it shows is its own
            }
            if (const UIElement* captioned = FindCaptionElement(*child)) {
                return captioned;
            }
        }
        return nullptr;
    }

    const UITextComponent* FindCaption(const UIElement& element) {
        const UIElement* captioned = FindCaptionElement(element);
        return captioned != nullptr ? captioned->GetComponent<UITextComponent>() : nullptr;
    }

    const String& GetText(const UIElement& element) {
        const UITextComponent* caption = FindCaption(element);
        return caption ? caption->text : EmptyText();
    }

    StringView GetBoundValue(PoolString bind) {
        if (bind.Empty()) {
            return {};
        }
        return CoreManager::GetUIVars().Get(bind);
    }

    bool HasValue(const UIElement& option, StringView value) {
        return !value.empty() && GetValue(option).ToStringView() == value;
    }

    void SyncOptions(UIElement& group, FunctionRef<bool(const UIElement&)> isChosen, bool disabled) {
        for (const auto& child : group.children) {
            if (!IsOption(*child)) {
                continue;
            }
            child->selected = isChosen(*child);
            child->groupDisabled = disabled;
        }
    }

}  // namespace BECore::UIChoice
